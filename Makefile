# Compila el firmware sin el IDE: sudo apt install make gcc-avr avr-libc arduino-core-avr
AVR     ?= /usr/share/arduino/hardware/arduino/avr
SKETCH  := firmware/gameport-adapter
B       ?= build
EXTRA   ?=
FLAGS   := -mmcu=atmega32u4 -DF_CPU=16000000L -DARDUINO=10819 -DARDUINO_AVR_LEONARDO -DARDUINO_ARCH_AVR \
           -DUSB_VID=0x2341 -DUSB_PID=0x8036 '-DUSB_MANUFACTURER="Arduino LLC"' '-DUSB_PRODUCT="Arduino Leonardo"' \
           -Os -ffunction-sections -fdata-sections -flto $(EXTRA) \
           -I$(AVR)/cores/arduino -I$(AVR)/variants/leonardo -I$(AVR)/libraries/HID/src -I$(SKETCH)
CXX     := avr-g++ $(FLAGS) -std=gnu++11 -fpermissive -fno-exceptions -fno-threadsafe-statics
CC      := avr-gcc $(FLAGS) -std=gnu11 -fno-fat-lto-objects
CORE    := $(wildcard $(AVR)/cores/arduino/*.c $(AVR)/cores/arduino/*.cpp $(AVR)/cores/arduino/*.S) $(AVR)/libraries/HID/src/HID.cpp
SRC     := $(wildcard $(SKETCH)/*.c)

all: $(B)/firmware.hex

$(B)/firmware.elf: $(wildcard $(SKETCH)/*) $(CORE)
	rm -rf $(B)/obj $(B)/core $(B)/core.a && mkdir -p $(B)/obj
	for f in $(CORE) $(SRC); do o=$(B)/obj/$$(basename $$f).o; \
	  case $$f in *.cpp) $(CXX) -c $$f -o $$o;; *.S) $(CC) -x assembler-with-cpp -c $$f -o $$o;; *) $(CC) -c $$f -o $$o;; esac || exit 1; done
	mkdir -p $(B)/core && for f in $(notdir $(CORE)); do mv $(B)/obj/$$f.o $(B)/core/; done && avr-gcc-ar rcs $(B)/core.a $(B)/core/*.o
	$(CXX) -x c++ -include Arduino.h -c $(SKETCH)/gameport-adapter.ino -o $(B)/obj/sketch.o
	avr-gcc -mmcu=atmega32u4 -Os -flto -fuse-linker-plugin -Wl,--gc-sections $(B)/obj/*.o $(B)/core.a -lm -o $@

$(B)/firmware.hex: $(B)/firmware.elf
	avr-objcopy -O ihex -R .eeprom $< $@
	avr-size $<

clean:
	rm -rf $(B)

# Requiere: sudo apt install simavr libsimavr-dev libelf-dev
$(B)/sim_test: test/sim_test.c test/golden.h
	mkdir -p $(B) && gcc -O2 -Wall -Wno-unused-parameter $< -o $@ -lsimavr -lelf

# El simulador de Ubuntu solo admite 5 endpoints USB (el chip tiene 7), asi que las
# pruebas usan una compilacion sin puerto serie USB (CDC_DISABLED).
test: $(B)/sim_test
	$(MAKE) B=$(B)/test EXTRA=-DCDC_DISABLED $(B)/test/firmware.elf
	$(B)/sim_test $(B)/test/firmware.elf 14
	$(B)/sim_test $(B)/test/firmware.elf 4
	$(B)/sim_test $(B)/test/firmware.elf 0

.PHONY: all test clean
