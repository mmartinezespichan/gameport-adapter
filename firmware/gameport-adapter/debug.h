// Registro de depuracion desactivado: sustituye al debug.h de Adapt-FFB-Joy.
#pragma once
#include <avr/pgmspace.h>
#define DEBUG_DETAIL 0
#define DoDebug(x) 0
#define LogText(...)
#define LogTextP(...)
#define LogTextLf(...)
#define LogTextLfP(...)
#define LogBinary(...)
#define LogBinaryLf(...)
#define LogData(...)
#define LogDataLf(...)
#define LogReport(...)
#define FlushDebugBuffer()
