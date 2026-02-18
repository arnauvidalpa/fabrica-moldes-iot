// ============================================================
// include/pins.h
// Asignación de pines por máquina usando strcmp() en tiempo
// de compilación → 100 % robusto independientemente de la
// posición o longitud del string MACHINE_ID.
// Versión: 1.2  |  Fecha: 2026-02-18
// ============================================================
#pragma once
#include "config.h"

// Macros de comparación de strings en tiempo de compilación
// GCC/G++ soporta __builtin_strcmp en contextos constantes
#define IS_OP003  (__builtin_strcmp(MACHINE_ID, "OP003") == 0)
#define IS_OP005  (__builtin_strcmp(MACHINE_ID, "OP005") == 0)
#define IS_OP006  (__builtin_strcmp(MACHINE_ID, "OP006") == 0)
#define IS_OP009  (__builtin_strcmp(MACHINE_ID, "OP009") == 0)

// ═══════════════════════════════════════════════════════════════
//  OP003  –  Disolución Soportes NaOH
//  4 válvulas solenoides | bomba PWM | aire | ultrasonidos
// ═══════════════════════════════════════════════════════════════
#if IS_OP003

  // Relés (activo LOW)
  #define PIN_VALV_1       26
  #define PIN_VALV_2       27
  #define PIN_VALV_3       14
  #define PIN_VALV_4       12
  #define PIN_BOMBA_PWM    25   // PWM LEDC canal 0
  #define PIN_AIRE         33   // inyección aire comprimido
  #define PIN_ULTRASONIDOS 32   // relé ultrasonidos

  // Entradas
  #define PIN_BTN_FASE     18   // "molde colocado / siguiente fase"
  #define PIN_BTN_EMERG    19   // parada emergencia (NC → FALLING)
  #define PIN_BTN_CICLO     5   // iniciar / repetir ciclo

  // LEDs (activo HIGH)
  #define PIN_LED_ESPERA   21   // amarillo – espera operario
  #define PIN_LED_ACTIVO   22   // verde    – ciclo en marcha
  #define PIN_LED_ERROR    23   // rojo     – alarma / emergencia

  // I2C LCD
  #define PIN_SDA           4
  #define PIN_SCL          15

  // Teclado 4×4
  #define KP_ROW0          13
  #define KP_ROW1          36
  #define KP_ROW2          39
  #define KP_ROW3          34
  #define KP_COL0          35
  #define KP_COL1          16
  #define KP_COL2          17
  #define KP_COL3           0

  // Capacidades de esta máquina
  #define HAS_VALVULAS      1
  #define NUM_VALVULAS      4
  #define HAS_BOMBA_PWM     1
  #define HAS_AIRE          1
  #define HAS_ULTRASONIDOS  1
  #define HAS_VENTURI       0
  #define HAS_CALEFACTOR    0
  #define HAS_PID           0
  #define HAS_TEMP          0
  #define HAS_LUZ_OP        0   // luz indicadora cambio de puerto
  #define HAS_BOMBA_LLEN    0   // bomba de llenado manual

  // Pines no usados → -1
  #define PIN_VENTURI      -1
  #define PIN_VALV_CALOR   -1
  #define PIN_VALV_PURGA   -1
  #define PIN_CALEFACTOR   -1
  #define PIN_VALV_CAMPANA -1
  #define PIN_TEMP_SENSOR  -1
  #define PIN_LED_TEMP_OK  -1
  #define PIN_LUZ_OPERARIO -1
  #define PIN_BOMBA_LLENADO -1

// ═══════════════════════════════════════════════════════════════
//  OP005  –  Aclarado (agua desionizada + ácido acético)
//  2 válvulas | bomba PWM | llenado manual | aire | US | luz
// ═══════════════════════════════════════════════════════════════
#elif IS_OP005

  #define PIN_VALV_1       26   // válvula agua desionizada
  #define PIN_VALV_2       27   // válvula ácido acético
  #define PIN_BOMBA_PWM    25   // PWM bomba circulación
  #define PIN_BOMBA_LLENADO 33  // relé bomba llenado (pulsación manual)
  #define PIN_AIRE         32   // inyección aire
  #define PIN_ULTRASONIDOS 14   // ultrasonidos
  #define PIN_LUZ_OPERARIO 12   // luz "cambiar puerto / conectar molde"

  #define PIN_BTN_FASE     18   // confirmar fase / inicio ciclo
  #define PIN_BTN_EMERG    19   // emergencia
  #define PIN_BTN_CICLO     5   // iniciar ciclo
  #define PIN_BTN_LLENADO  17   // pulsador momentáneo llenado manual

  #define PIN_LED_ESPERA   21
  #define PIN_LED_ACTIVO   22
  #define PIN_LED_ERROR    23

  #define PIN_SDA           4
  #define PIN_SCL          15

  #define KP_ROW0          13
  #define KP_ROW1          36
  #define KP_ROW2          39
  #define KP_ROW3          34
  #define KP_COL0          35
  #define KP_COL1          16
  #define KP_COL2           0
  #define KP_COL3           2

  #define HAS_VALVULAS      1
  #define NUM_VALVULAS      2
  #define HAS_BOMBA_PWM     1
  #define HAS_AIRE          1
  #define HAS_ULTRASONIDOS  1
  #define HAS_VENTURI       0
  #define HAS_CALEFACTOR    0
  #define HAS_PID           0
  #define HAS_TEMP          0
  #define HAS_LUZ_OP        1
  #define HAS_BOMBA_LLEN    1

  #define PIN_VALV_3       -1
  #define PIN_VALV_4       -1
  #define PIN_VENTURI      -1
  #define PIN_VALV_CALOR   -1
  #define PIN_VALV_PURGA   -1
  #define PIN_CALEFACTOR   -1
  #define PIN_VALV_CAMPANA -1
  #define PIN_TEMP_SENSOR  -1
  #define PIN_LED_TEMP_OK  -1

// ═══════════════════════════════════════════════════════════════
//  OP006  –  Secado Molde + OP010 Extracción Acetona
//  Misma placa, dos modos vía MQTT cmd/start {"op":"OP006|OP010"}
//  PID temperatura | Venturi | purga | calentamiento
// ═══════════════════════════════════════════════════════════════
#elif IS_OP006

  #define PIN_CALEFACTOR   26   // SSR o relé calefactor de aire
  #define PIN_VALV_CALOR   27   // solenoide modo calentamiento suave
  #define PIN_VALV_PURGA   14   // solenoide modo purga (pulsos)
  #define PIN_VENTURI      12   // Venturi (vacío)
  #define PIN_VALV_CAMPANA 33   // electroválvula salida campana vacío
  #define PIN_TEMP_SENSOR  32   // DS18B20 OneWire
  #define PIN_BOMBA_PWM    25   // reservado / no usado actualmente

  #define PIN_BTN_FASE     18   // iniciar ciclo
  #define PIN_BTN_EMERG    19   // emergencia
  #define PIN_BTN_CICLO     5   // repetir ciclo

  #define PIN_LED_ESPERA   21
  #define PIN_LED_ACTIVO   22
  #define PIN_LED_ERROR    23
  #define PIN_LED_TEMP_OK  13   // azul – temperatura alcanzada

  #define PIN_SDA           4
  #define PIN_SCL          15

  #define KP_ROW0          16
  #define KP_ROW1          17
  #define KP_ROW2          34
  #define KP_ROW3          35
  #define KP_COL0          36
  #define KP_COL1          39
  #define KP_COL2           0
  #define KP_COL3           2

  #define HAS_VALVULAS      0
  #define NUM_VALVULAS      0
  #define HAS_BOMBA_PWM     0
  #define HAS_AIRE          0
  #define HAS_ULTRASONIDOS  0
  #define HAS_VENTURI       1
  #define HAS_CALEFACTOR    1
  #define HAS_PID           1   // ← PID activo SOLO en OP006
  #define HAS_TEMP          1
  #define HAS_LUZ_OP        0
  #define HAS_BOMBA_LLEN    0
  #define USE_DS18B20       1   // 1=DS18B20, 0=NTC/ADC

  #define PIN_VALV_1       -1
  #define PIN_VALV_2       -1
  #define PIN_VALV_3       -1
  #define PIN_VALV_4       -1
  #define PIN_AIRE         -1
  #define PIN_ULTRASONIDOS -1
  #define PIN_LUZ_OPERARIO -1
  #define PIN_BOMBA_LLENADO -1

// ═══════════════════════════════════════════════════════════════
//  OP009  –  Disolución Molde (Acetona)
//  US | bomba neumática | sensor temperatura acetona | 3 fases
// ═══════════════════════════════════════════════════════════════
#elif IS_OP009

  #define PIN_ULTRASONIDOS 26   // relé ultrasonidos baño acetona
  #define PIN_BOMBA_PWM    25   // control compresor bomba neumática
  #define PIN_VALV_ENTRADA 27   // válvula entrada acetona
  #define PIN_VALV_SALIDA  14   // válvula salida / destilado
  #define PIN_TEMP_SENSOR  32   // DS18B20 temperatura acetona

  #define PIN_BTN_FASE     18   // confirmar cambio de fase
  #define PIN_BTN_EMERG    19   // emergencia
  #define PIN_BTN_CICLO     5   // pedir nuevo ciclo

  #define PIN_LED_ESPERA   21
  #define PIN_LED_ACTIVO   22
  #define PIN_LED_ERROR    23

  #define PIN_SDA           4
  #define PIN_SCL          15

  #define KP_ROW0          13
  #define KP_ROW1          16
  #define KP_ROW2          17
  #define KP_ROW3          34
  #define KP_COL0          35
  #define KP_COL1          36
  #define KP_COL2          39
  #define KP_COL3           0

  #define HAS_VALVULAS      0
  #define NUM_VALVULAS      0
  #define HAS_BOMBA_PWM     1
  #define HAS_AIRE          0
  #define HAS_ULTRASONIDOS  1
  #define HAS_VENTURI       0
  #define HAS_CALEFACTOR    0
  #define HAS_PID           0
  #define HAS_TEMP          1
  #define HAS_LUZ_OP        0
  #define HAS_BOMBA_LLEN    0
  #define USE_DS18B20       1

  #define PIN_VALV_1       -1
  #define PIN_VALV_2       -1
  #define PIN_VALV_3       -1
  #define PIN_VALV_4       -1
  #define PIN_AIRE         -1
  #define PIN_VENTURI      -1
  #define PIN_VALV_CALOR   -1
  #define PIN_VALV_PURGA   -1
  #define PIN_CALEFACTOR   -1
  #define PIN_VALV_CAMPANA -1
  #define PIN_LED_TEMP_OK  -1
  #define PIN_LUZ_OPERARIO -1
  #define PIN_BOMBA_LLENADO -1

#else
  #error "MACHINE_ID no reconocido. Valores válidos: OP003, OP005, OP006, OP009"
#endif

// ── Pines comunes (independientes de máquina) ───────────────
// PIN_BUILTIN_LED definido en config.h (= 2)
