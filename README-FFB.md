# Force Feedback (SideWinder FFB Pro) en Necroware

Rama `force-feedback`, sobre necroware/gameport-adapter f4aebc8. **Experimental: probado solo en simulación.**

## Qué hace
- Si detecta un FFB Pro, se presenta como joystick USB HID PID y traduce los efectos a MIDI por D5 (GamePort pin 12).
- Con cualquier otro joystick usa el descriptor HID original.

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
- Margen pila-heap medido: 402 bytes (FFB) y 288 (otros) en la compilación de prueba. El binario con puerto serie usa 112 bytes más de RAM estática, así que se estima 290 y 176.
- Custom Force Data: el descriptor declara 16 bytes y la estructura 15; se acepta y no se usa (como en el original).
- La ganancia global (Device Gain) se ignora, igual que en Adapt-FFB-Joy.
- 11 efectos cargados como máximo (18 en Adapt-FFB-Joy), por la RAM.
- Si el joystick se desconecta, hay que reconectar el USB para reiniciar los motores.
- El FFB Wheel no está integrado.
- Un usuario reportó que la inicialización del FFB Pro fallaba en Necroware (issue #12).

## Créditos
Necroware (GPL-3.0); Adapt-FFB-Joy de Tero Loimuneva, Saku Kekkonen y colaboradores (licencia permisiva, en cada archivo); fork Pro Micro de juchong.
