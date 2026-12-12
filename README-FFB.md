# Force Feedback (SideWinder FFB Pro) en Necroware

Rama `force-feedback`, sobre necroware/gameport-adapter f4aebc8. **Experimental: probado solo en simulación.**

## Qué hace
- Si detecta un FFB Pro, se presenta como joystick USB HID PID y traduce los efectos a MIDI por D5 (GamePort pin 12).
- Con cualquier otro joystick usa el descriptor HID original.

## Protecciones
- **Parada segura:** si el PC deja de consultar el adaptador durante más de 250 ms con Force Feedback en uso (juego o driver cerrado, USB en suspensión o desconectado mientras el joystick alimenta el adaptador), se detienen y liberan todos los efectos y se activa el autocentrado. Una sola vez, hasta que el PC vuelva a usar FFB.
- **Watchdog (1 s):** si el firmware se bloquea, el chip se reinicia. Esperar a que se conecte un joystick no cuenta como bloqueo.
- **Reinicio del joystick:** si deja de responder y vuelve a detectarse, se repite la secuencia de arranque y se liberan los efectos.
- **Arranque centrado:** al encender, el joystick queda con autocentrado hasta que un juego toma el control (el original lo dejaba suelto).
- **Stop All:** la orden del juego detiene todos los efectos (el original solo desactivaba el autocentrado).
- No hay tope de fuerza: la intensidad máxima es la que pida el juego.

## Compilar, probar, grabar (Ubuntu / WSL2)
    sudo apt install make gcc gcc-avr avr-libc arduino-core-avr simavr libsimavr-dev libelf-dev
    make          # build/firmware.hex
    make test     # pruebas en ATmega32U4 simulado

Grabar en el Pro Micro (pulsa reset dos veces y usa el puerto del bootloader; en Windows, COMx):

    avrdude -p atmega32u4 -c avr109 -P COMx -b 57600 -D -U flash:w:firmware.hex:i

Interruptores: SW1, SW2 y SW3 en ON, SW4 en OFF (Sidewinder).

## Primera prueba con hardware
1. Conecta el joystick (con su fuente) y después el USB.
2. En Windows, `joy.cpl`: ejes, botones y hat.
3. Prueba un efecto suave (juego o utilidad de FFB) sin apretar la palanca con fuerza.
Recomendado: resistencia de 220 ohm en serie en la línea MIDI (la placa la conecta directa a D5).

## Límites
- No probado: motores, niveles eléctricos, Windows, Linux ni juegos.
- `make test` compila con `CDC_DISABLED` porque el simulador de Ubuntu admite 5 endpoints USB; el binario a grabar sí lleva puerto serie.
- El joystick simulado sigue el protocolo que espera el firmware: no valida el del joystick real.
- Margen pila-heap medido: 341 bytes (FFB) y 280 (otros) en la compilación de prueba. El binario con puerto serie usa 112 bytes más de RAM estática, así que se estima unos 229 y 168.
- Custom Force Data: el descriptor declara 16 bytes y la estructura 15; se acepta y no se usa (como en el original).
- La ganancia global (Device Gain) se ignora, igual que en Adapt-FFB-Joy.
- 11 efectos cargados como máximo (18 en Adapt-FFB-Joy), por la RAM.
- Un juego colgado que deja de enviar órdenes, pero cuyo PC sigue consultando el USB, no se detecta: el efecto activo continúa hasta que el juego o Windows lo paran.
- En Linux, usbhid deja de consultar cuando ninguna aplicación tiene abierto el joystick; eso activa la parada segura, lo cual es lo esperado.
- Tras una parada segura o un reinicio del joystick, el juego debe volver a cargar sus efectos; DirectInput lo hace al recuperar el dispositivo, pero no se ha comprobado.
- El FFB Wheel no está integrado.
- Un usuario reportó que la inicialización del FFB Pro fallaba en Necroware (issue #12).

## Créditos
Necroware (GPL-3.0); Adapt-FFB-Joy de Tero Loimuneva, Saku Kekkonen y colaboradores (licencia permisiva, en cada archivo); fork Pro Micro de juchong.
