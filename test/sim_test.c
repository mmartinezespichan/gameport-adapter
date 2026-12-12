/* Pruebas de extremo a extremo: firmware real en un ATmega32U4 simulado (simavr),
 * con un PC (USB) y un SideWinder (GamePort) simulados alrededor. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <simavr/sim_avr.h>
#include <simavr/sim_elf.h>
#include <simavr/sim_cycle_timers.h>
#include <simavr/avr_ioport.h>
#include <simavr/avr_usb.h>

#define US(x) ((avr_cycle_count_t)(x) * 16)
static avr_t *a;
static int fails, resets;
static unsigned brk_addr, heap_start, minsp = 0xFFFF, margin = 0xFFFF;
static void watch_stack(void) {
  if (a->pc == 0 && a->cycle > 16000) resets++;        /* distancia minima entre la pila y el heap */
  unsigned sp = a->data[0x5d] | a->data[0x5e] << 8, brk = a->data[brk_addr] | a->data[brk_addr + 1] << 8;
  if (brk < heap_start) brk = heap_start;
  if (sp < 0x100) return;
  if (sp < minsp) minsp = sp;
  if (a->cycle > 16000 && sp - brk < margin) margin = sp > brk ? sp - brk : 0;
}
#define CHECK(c, ...) do { int ok_ = (c); printf("%s ", ok_ ? "  OK " : "FALLA"); printf(__VA_ARGS__); puts(""); if (!ok_) fails++; } while (0)

/* ---------- SideWinder simulado ---------- */
static int joy_id = 14;                 /* 14 = Force Feedback Pro, 0 = sin joystick */
static int joy_present = 1;
static uint64_t joy_bits;
static int clocks_left, clock_idx, phase, busy, reads;
static void pin(char port, int bit, int v) { avr_raise_irq(avr_io_getirq(a, AVR_IOCTL_IOPORT_GETIRQ(port), bit), v); }

static avr_cycle_count_t clock_cb(avr_t *av, avr_cycle_count_t when, void *p) {
  if (phase == 0) {                     /* flanco de bajada: preparar datos */
    if (clocks_left == 0) { busy = 0; reads++; return 0; }
    int v = clock_idx < 16 ? (joy_bits >> (3 * clock_idx)) & 7 : 0;
    pin('B', 4, v & 1); pin('B', 2, (v >> 1) & 1); pin('E', 6, (v >> 2) & 1);
    pin('B', 6, 0); phase = 1;
  } else {                              /* flanco de subida: el firmware lee */
    pin('B', 6, 1); phase = 0; clock_idx++; clocks_left--;
  }
  return when + US(5);
}
static void trigger_cb(avr_irq_t *irq, uint32_t v, void *p) {
  static int last; int rise = v && !last; last = v;
  if (!rise || !joy_present) return;
  if (!busy) { busy = 1; clocks_left = 16; clock_idx = 0; phase = 0; avr_cycle_timer_register(a, US(30), clock_cb, 0); }
  else if (clocks_left < 16) clocks_left += joy_id;   /* consulta de identificacion */
}
static uint64_t make_packet(int x, int y, int thr, int rud, int hat, int buttons) {
  uint64_t v = (uint64_t)(~buttons & 0xFF) | (1ULL << 8) | ((uint64_t)x << 9) | ((uint64_t)y << 19) |
               ((uint64_t)thr << 29) | ((uint64_t)rud << 36) | ((uint64_t)hat << 42);
  if (!(__builtin_popcountll(v) & 1)) v |= 1ULL << 46;   /* paridad impar */
  return v;
}

/* ---------- captura MIDI en D5 (PC6), 31250 8N1 ---------- */
static struct { avr_cycle_count_t t; int v; } ed[60000];
static int ne, overlap;
static void midi_cb(avr_irq_t *irq, uint32_t v, void *p) {
  if (ne < 60000 && (!ne || ed[ne - 1].v != (int)v)) { ed[ne].t = a->cycle; ed[ne].v = v; ne++; if (busy) overlap++; }
}
static int midi_take(unsigned char *out, int max) {
  int k = 0, n = 0, bad = 0;
  while (k < ne) {
    if (ed[k].v) { k++; continue; }
    avr_cycle_count_t t0 = ed[k].t; int j = k, lv = 0, b = 0;
    for (int bit = 1; bit <= 9; bit++) {
      avr_cycle_count_t t = t0 + bit * 512 + 256;
      while (j + 1 < ne && ed[j + 1].t <= t) j++;
      lv = ed[j].v; if (bit < 9) b |= lv << (bit - 1);
    }
    if (!lv) bad++;
    if (n < max) out[n++] = b;
    while (k < ne && ed[k].t <= t0 + 9 * 512 + 256) k++;
  }
  ne = 0;
  return bad ? -1 : n;
}
static void hex(char *s, const unsigned char *d, int n) { *s = 0; for (int i = 0; i < n; i++) sprintf(s + strlen(s), i ? " %02x" : "%02x", d[i]); }
static void expect_midi(const char *what, const char *want) {
  unsigned char d[512]; char got[1600]; int n = midi_take(d, 512); hex(got, d, n < 0 ? 0 : n);
  CHECK(n >= 0 && !strcmp(got, want), "%s", what);
  if (strcmp(got, want)) printf("        esperado: %s\n        recibido: %s\n", want, got);
}

/* ---------- PC simulado ---------- */
static int poll_ep, poll_on = 1, last_n;  /* el PC consulta el endpoint IN cada 1 ms */
static unsigned char last_in[64];
static avr_cycle_count_t next_poll;
static void poll(void) {
  if (!poll_ep || !poll_on || a->cycle < next_poll) return;
  next_poll = a->cycle + US(1000);
  unsigned char b[64]; struct avr_io_usb io = { poll_ep, 64, b };
  if (avr_ioctl(a, AVR_IOCTL_USB_READ, &io) == 0 && io.sz) { last_n = io.sz; memcpy(last_in, b, io.sz); }
}
static void run_ms(int ms) {
  avr_cycle_count_t end = a->cycle + US(1000) * ms;
  while (a->cycle < end) { int s = avr_run(a); watch_stack(); poll(); if (s == cpu_Done || s == cpu_Crashed) { puts("FALLA la CPU se detuvo"); exit(1); } }
}
static void step(void) { for (int i = 0; i < 200; i++) { avr_run(a); watch_stack(); } }
static int usb_io(uint32_t ctl, int ep, unsigned char *buf, int sz, int *got) {
  struct avr_io_usb io = { ep, sz, buf };
  for (int tries = 0; tries < 20000; tries++) {
    io.pipe = ep; io.sz = sz; io.buf = buf;
    int r = avr_ioctl(a, ctl, &io);
    if (r == 0) { if (got) *got = io.sz; step(); return 0; }
    if (r == AVR_IOCTL_USB_STALL) return r;
    step();
  }
  return -99;
}
static int ctrl(int type, int req, int value, int index, int len, unsigned char *data) {
  unsigned char s[8] = { type, req, value, value >> 8, index, index >> 8, len, len >> 8 };
  struct avr_io_usb io = { 0, 8, s };
  avr_ioctl(a, AVR_IOCTL_USB_SETUP, &io);
  step(); step();
  int total = 0, n = 0;
  if (type & 0x80) {
    unsigned char pkt[64];
    while (total < len) {
      if (usb_io(AVR_IOCTL_USB_READ, 0, pkt, 64, &n)) return -1;
      if (n > len - total) n = len - total;
      memcpy(data + total, pkt, n); total += n;
      if (n < 64) break;
    }
    usb_io(AVR_IOCTL_USB_WRITE, 0, pkt, 0, 0);
  } else {
    if (len && usb_io(AVR_IOCTL_USB_WRITE, 0, data, len, 0)) return -1;
    unsigned char pkt[64]; usb_io(AVR_IOCTL_USB_READ, 0, pkt, 64, &n);
    total = len;
  }
  run_ms(8);
  return total;
}
static int in_report(int ep, unsigned char *out) {   /* ultimo informe de entrada */
  poll_ep = ep; last_n = 0;
  run_ms(80);
  memcpy(out, last_in, last_n);
  return last_n;
}
static void send_out(int ep, const unsigned char *d, int n) {
  unsigned char b[64]; memcpy(b, d, n);
  if (usb_io(AVR_IOCTL_USB_WRITE, ep, b, n, 0)) { puts("FALLA no se pudo enviar el informe OUT"); fails++; }
  run_ms(60);
}

static void boot(const char *elf) {
  elf_firmware_t f; memset(&f, 0, sizeof f);
  if (elf_read_firmware(elf, &f)) { fprintf(stderr, "no se pudo leer %s\n", elf); exit(2); }
  strcpy(f.mmcu, "atmega32u4"); f.frequency = 16000000;
  a = avr_make_mcu_by_name(f.mmcu); avr_init(a); avr_load_firmware(a, &f);
  a->log = 1;
  /* interruptores DIP en 0111 (Sidewinder): D14, D15 y D20 a masa */
  avr_ioport_external_t xb = { .name = 'B', .mask = (1 << 1) | (1 << 3), .value = 0 };
  avr_ioport_external_t xf = { .name = 'F', .mask = (1 << 5), .value = 0 };
  avr_ioctl(a, AVR_IOCTL_IOPORT_SET_EXTERNAL('B'), &xb);
  avr_ioctl(a, AVR_IOCTL_IOPORT_SET_EXTERNAL('F'), &xf);
  pin('B', 6, 1);
  avr_irq_register_notify(avr_io_getirq(a, AVR_IOCTL_IOPORT_GETIRQ('F'), 7), trigger_cb, 0);
  avr_irq_register_notify(avr_io_getirq(a, AVR_IOCTL_IOPORT_GETIRQ('C'), 6), midi_cb, 0);
  run_ms(2);
  avr_ioctl(a, AVR_IOCTL_USB_VBUS, (void *)1);
  run_ms(5);
  avr_ioctl(a, AVR_IOCTL_USB_RESET, 0);
}

#include "golden.h"

int main(int argc, char **argv) {
  if (argc > 2) joy_id = atoi(argv[2]);
  int ffb = joy_id == 14;
  if (joy_id == 0) {
    joy_present = 0;
    boot(argv[1]);
    puts("== Sin joystick conectado ==");
    run_ms(3000);
    unsigned char dd[18];
    CHECK(a->data[0x60] & (1 << 3), "watchdog activo");
    CHECK(resets == 0, "3 s esperando al joystick sin reinicios del watchdog");
    CHECK(ctrl(0x80, 6, 0x0100, 0, 18, dd) == 18, "el USB sigue respondiendo");
    CHECK(ne == 0, "no se envia MIDI");
    printf("%s: %d fallo(s)\n", fails ? "RESULTADO CON FALLOS" : "RESULTADO OK", fails);
    return fails != 0;
  }
  joy_bits = make_packet(700, 300, 100, 40, 3, 0x05);
  elf_firmware_t syms; memset(&syms, 0, sizeof syms); elf_read_firmware(argv[1], &syms);
  for (uint32_t i = 0; i < syms.symbolcount; i++) {
    if (!strcmp(syms.symbol[i]->symbol, "__brkval")) brk_addr = syms.symbol[i]->addr & 0xFFFF;
    if (!strcmp(syms.symbol[i]->symbol, "__heap_start")) heap_start = syms.symbol[i]->addr & 0xFFFF;
  }
  if (!brk_addr || !heap_start) { puts("FALLA faltan simbolos del heap"); return 1; }
  boot(argv[1]);
  run_ms(1200);                          /* deteccion + arranque de motores */

  unsigned char d[2048], r[64];
  puts(ffb ? "== SideWinder Force Feedback Pro ==" : "== SideWinder Precision Pro (sin FFB) ==");
  CHECK(a->data[0x60] & (1 << 3), "watchdog activo");
  if (ffb) expect_midi("secuencia de arranque igual a la original, terminando con autocentrado", GOLD_INIT);
  else CHECK(ne == 0, "no se envia MIDI a un joystick sin FFB");

  CHECK(ctrl(0x80, 6, 0x0100, 0, 18, d) == 18, "descriptor de dispositivo");
  ctrl(0x00, 5, 7, 0, 0, d);             /* SET_ADDRESS */
  int n = ctrl(0x80, 6, 0x0200, 0, 255, d);
  int itf = -1, in = 0, out = 0, hidlen = 0, cur = -1;
  for (int i = 0; i + 1 < n && d[i]; i += d[i]) {
    if (d[i + 1] == 4) { cur = d[i + 2]; if (d[i + 5] == 3) itf = cur; }
    if (d[i + 1] == 0x21 && cur == itf) hidlen = d[i + 7] | d[i + 8] << 8;
    if (d[i + 1] == 5 && cur == itf) { if (d[i + 2] & 0x80) in = d[i + 2] & 15; else out = d[i + 2]; }
  }
  CHECK(itf >= 0 && in && (ffb ? out != 0 : out == 0), "interfaz HID %d: endpoint IN %d, OUT %d", itf, in, out);
  ctrl(0x00, 9, 1, 0, 0, d);             /* SET_CONFIGURATION */
  n = ctrl(0x81, 6, 0x2200, itf, hidlen, d);
  int pid = 0; for (int i = 0; i + 1 < n; i++) pid |= d[i] == 0x05 && d[i + 1] == 0x0F;
  CHECK(n == hidlen && pid == ffb, "descriptor HID completo (%d bytes), pagina PID: %s", n, pid ? "si" : "no");

  n = in_report(in, r);
  if (ffb) {
    int x = (int16_t)(r[1] | r[2] << 8), y = (int16_t)(r[3] | r[4] << 8);
    CHECK(n == 10 && r[0] == 1 && x == 700 - 512 && y == 300 - 512, "ejes X=%d Y=%d", x, y);
    CHECK(r[5] == 40 && (int8_t)r[6] == 100 - 64, "giro=%d acelerador=%d", r[5], (int8_t)r[6]);
    CHECK((r[7] | r[8] << 8) == 0x05 && r[9] == 2, "botones=0x%02x hat=%d", r[7] | r[8] << 8, r[9]);
  } else {
    CHECK(n > 1 && r[0] == 3, "informe de entrada original de Necroware (ID %d, %d bytes)", r[0], n);
  }

  if (ffb) {
    ne = 0; overlap = 0;
    CHECK(ctrl(0xA1, 1, 0x0307, itf, 5, d) == 5 && d[0] == 7 && d[3] == 10, "PID Pool: 10 efectos simultaneos");
    unsigned char c1[4] = { 5, 1, 0, 0 };
    ctrl(0x21, 9, 0x0305, itf, 4, c1);
    CHECK(ctrl(0xA1, 1, 0x0306, itf, 5, d) == 5 && d[0] == 6 && d[1] == 2 && d[2] == 1, "crear efecto constante: id=%d estado=%d", d[1], d[2]);
    unsigned char cf[] = { 5, 2, 200, 0 }, se[] = { 1, 2, 1, 0xE8, 3, 0, 0, 0, 0, 255, 0, 4, 64, 0 }, op[] = { 10, 2, 1, 1 };
    send_out(out, cf, sizeof cf); send_out(out, se, sizeof se);
    expect_midi("fuerza constante: SysEx correcto en D5", GOLD_CONST);
    send_out(out, op, sizeof op);
    expect_midi("iniciar efecto constante", "b5 20 02");

    unsigned char c2[4] = { 5, 4, 0, 0 };
    ctrl(0x21, 9, 0x0305, itf, 4, c2);
    CHECK(ctrl(0xA1, 1, 0x0306, itf, 5, d) == 5 && d[1] == 3 && d[2] == 1, "crear efecto senoidal: id=%d", d[1]);
    unsigned char pe[] = { 4, 3, 180, 0, 0, 100, 0 }, se2[] = { 1, 3, 4, 0xD0, 7, 0, 0, 0, 0, 255, 0, 4, 0, 0 };
    send_out(out, pe, sizeof pe); send_out(out, se2, sizeof se2);
    expect_midi("vibracion senoidal: SysEx correcto en D5", GOLD_SINE);
    op[1] = 3; send_out(out, op, sizeof op);
    expect_midi("iniciar vibracion", "b5 20 03");
    op[2] = 3; send_out(out, op, sizeof op);
    expect_midi("detener vibracion", "b5 30 03");
    unsigned char bf[] = { 11, 3 }; send_out(out, bf, sizeof bf);
    expect_midi("liberar efecto", "b5 10 03");

    unsigned char bad1[] = { 10, 200, 1, 1 }, bad2[] = { 5, 0, 1, 0 }, bad3[] = { 1, 2 }, bad4[] = { 99, 1 };
    send_out(out, bad1, 4); send_out(out, bad2, 4); send_out(out, bad3, 2); send_out(out, bad4, 2);
    CHECK(ne == 0, "informes invalidos ignorados");

    int before = reads;
    for (int i = 0; i < 30; i++) { cf[2] = i * 8; send_out(out, cf, sizeof cf); }
    ne = 0;
    joy_bits = make_packet(100, 900, 0, 0, 0, 0);
    n = in_report(in, r);
    CHECK(reads > before && (int16_t)(r[1] | r[2] << 8) == 100 - 512 && r[9] == 8, "la lectura sigue viva tras 30 cambios de fuerza seguidos");
    CHECK(overlap == 0, "nunca se envia MIDI mientras se lee el joystick");

    /* estres: 300 informes aleatorios (validos e invalidos), semilla fija */
    srand(12345);
    static const int lens[15] = { 2, 14, 8, 5, 7, 4, 4, 16, 3, 2, 4, 2, 2, 2, 5 };
    for (int i = 0; i < 300; i++) {
      unsigned char b[16]; int id = rand() % 15, l = lens[id] ? lens[id] : 2;
      if (i % 4 == 0) l = 1 + rand() % 16;           /* longitudes erroneas */
      for (int k = 0; k < l; k++) b[k] = rand();
      b[0] = id; if (rand() % 2) b[1] = 1 + rand() % 14; /* ids de efecto plausibles */
      if (i % 10 == 0) { unsigned char c[4] = { 5, 1 + rand() % 12, 0, 0 }; ctrl(0x21, 9, 0x0305, itf, 4, c); }
      unsigned char k[64]; memcpy(k, b, l);
      if (usb_io(AVR_IOCTL_USB_WRITE, out, k, l, 0)) { fails++; break; }
      run_ms(15);
    }
    ne = 0;
    joy_bits = make_packet(512, 512, 64, 32, 5, 0x80);
    n = in_report(in, r);
    CHECK(resets == 0 && (int16_t)(r[1] | r[2] << 8) == 0 && r[9] == 4, "estres con 300 informes aleatorios: sin reinicios y la lectura sigue viva");
    ctrl(0x21, 9, 0x0305, itf, 4, c1);
    CHECK(ctrl(0xA1, 1, 0x0306, itf, 5, d) == 5 && d[0] == 6, "tras el estres se pueden seguir creando efectos (estado=%d)", d[2]);

    /* Stop All del juego: debe detener los efectos, no solo el autocentrado */
    run_ms(100); ne = 0;
    unsigned char dc[] = { 12, 3 }; send_out(out, dc, sizeof dc); run_ms(100);
    expect_midi("Stop All del juego detiene todos los efectos", "b5 30 7f c5 01 b5 7c 7f a5 7f 00 c5 06");

    /* parada segura: fuerza activa y el PC deja de consultar */
    ctrl(0x21, 9, 0x0305, itf, 4, c1); ctrl(0xA1, 1, 0x0306, itf, 5, d);
    int eid = d[1]; cf[1] = eid; se[1] = eid; op[1] = eid; op[2] = 1; cf[2] = 250;
    send_out(out, cf, sizeof cf); send_out(out, se, sizeof se); send_out(out, op, sizeof op);
    run_ms(100); ne = 0;
    poll_on = 0;
    avr_cycle_count_t t_lost = a->cycle;
    run_ms(500);
    avr_cycle_count_t t_first = ne ? ed[0].t : 0;
    expect_midi("PC sin respuesta: se detienen y liberan los efectos y se activa el autocentrado", "b5 30 7f b5 10 7f c5 01");
    double ms = t_first ? (t_first - t_lost) / 16000.0 : -1;
    CHECK(t_first && ms <= 300, "la parada llega a los %.0f ms (limite 300)", ms);
    run_ms(500);
    CHECK(ne == 0, "la parada se envia una sola vez");
    poll_on = 1; run_ms(300);
    CHECK(ne == 0, "al volver el PC no se reenvia nada");
    joy_bits = make_packet(600, 400, 0, 0, 0, 0);
    n = in_report(in, r);
    CHECK((int16_t)(r[1] | r[2] << 8) == 600 - 512, "tras la parada la lectura sigue viva");

    /* sin uso de FFB, un PC que deja de consultar no genera MIDI */
    poll_on = 0; run_ms(600); poll_on = 1; run_ms(100);
    CHECK(ne == 0, "sin efectos en uso, la falta de consultas no envia nada");

    /* el joystick se desconecta y vuelve: se repite la secuencia de arranque */
    joy_present = 0; run_ms(800);
    CHECK(ne == 0, "joystick desconectado: no se envia MIDI");
    joy_present = 1; run_ms(1500);
    expect_midi("joystick reconectado: se repite la secuencia de arranque", GOLD_INIT);
    n = in_report(in, r);
    CHECK((int16_t)(r[1] | r[2] << 8) == 600 - 512, "joystick reconectado: la lectura vuelve");
    CHECK(resets == 0, "ningun reinicio del watchdog en toda la prueba");
  }
  CHECK(resets == 0, "sin reinicios");
  CHECK(margin >= 128, "margen minimo entre pila y heap: %u bytes", margin);
  printf("%s: %d fallo(s)\n", fails ? "RESULTADO CON FALLOS" : "RESULTADO OK", fails);
  return fails != 0;
}
