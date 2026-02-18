Sistema de Control, Monitorización y Trazabilidad
Fábrica de Moldes Impresos en 3D y Piezas Sintéticas (Corazones Sintéticos y Componentes Biomédicos)
Versión: 1.1
Fecha: 18 de febrero de 2026
Autor: Arnau Vidal Parreu
Estado: Listo para desarrollo con IA (Claude 3.5 / Grok 4 / Cursor) y simulación Wokwi

1. Introducción y Objetivos del Sistema
Este documento define de forma completa, clara y escalable el sistema de control industrial que gestionará toda la línea de fabricación.
Objetivos principales:

Registrar de forma unificada y trazable todas las operaciones (manuales y automáticas).
Controlar automáticamente 4 máquinas críticas mediante ESP32.
Gestionar recetas de proceso versionadas (RP-OPxxx_YY) con tabla editable en Dashboard.
Permitir que un operario gestione TODO desde una única tablet (mismo formato para las 11 operaciones).
Ser 100 % simulable en Wokwi antes de comprar hardware.
Ser escalable a más referencias, operarios, materiales, defectos, consumibles, máquinas, etc.

Arquitectura de alto nivel (recomendada):

Node-RED (centro de control)
MQTT (Mosquitto local o HiveMQ Cloud)
ESP32 (solo en las máquinas indicadas)
Base de datos PostgreSQL (recomendada)
Dashboard 2.0 en tablet


2. Descripción General del Proceso de Fabricación
Todas las operaciones se ejecutan en serie para cada Número de Serie (SN).
Codificación estandarizada:

SN (Número de Serie único):YYYYMMDDHHMMSS-XXXX (ej: 20260218143527-A3F2)
Referencia de modelo:R-X-YYYY_ZZ
R = Referencia
X = E (Estructural) | N (Neuro) | P (Periférico) | O (Otros) | C (Corazón sintético)
YYYY = número secuencial
ZZ = revisión

Material de inyección final:M-X-YYY
X = S (Silicona) | R (Resina) | I (Impresión 3D)


Flujo completo de 11 operaciones:
OP001 → OP002 → OP003 → OP004 → OP005 → OP006 → OP007 → OP008 → OP009 → OP010 → OP011

3. Arquitectura Técnica del Sistema
Comunicación: MQTT con topic tree:
fabrica/ordenes/{sn}/...
fabrica/maquinas/{machine_id}/{tipo} (estado, comando, telemetría, receta)
Dispositivos ESP32 (4 máquinas):

OP003 – Disolución soportes (NaOH)
OP005 – Aclarado
OP006/OP010 – Secado / Extracción acetona (misma máquina, dos recetas)
OP009 – Disolución molde (acetona)

Interfaz operario: Dashboard Node-RED único + teclado numérico en cada ESP32 para introducir SN rápidamente.
Base de datos (PostgreSQL recomendada):

Tablas principales: ordenes, sn_registros, recetas (con versionado), registros_op, consumibles, operarios, defectos, audit_log.


4. Modelo de Datos y Escalabilidad

Toda receta tiene versión y historial completo (quién, cuándo, qué cambió).
Todos los registros de operación incluyen: fecha/hora inicio, fecha/hora fin, OK/NOK, observaciones, parámetros reales usados, consumibles.
Estructura preparada para añadir en el futuro: operarios, tipos de defecto, nuevos materiales, nuevas máquinas, etc.


5. Descripción Detallada de Cada Operación
OP001 – Fabricación Molde (Impresora 3D Bambu Lab H2D – manual por ahora)
Objetivo: Fabricar el molde prismático 150×150×250 mm con cavidades internas y puertos.
Materiales: ABS (base) + PLA (soporte soluble).
Datos a introducir/registrar: SN, referencia modelo, material inyección final, cantidad ABS (g), cantidad PLA (g), fecha/hora inicio/fin, OK/NOK, observaciones.
Receta: RP-OP001_YY (parámetros de impresión – por ahora manual).
OP002 – Fresado / Corte (CNC – manual)
Objetivo: Exponer estructura giroide y facilitar inmersión en baños.
Datos a registrar: SN, receta RP-OP002_YY (programa CNC), inicio/fin, OK/NOK, observaciones.
OP003 – Disolución soportes (NaOH) – CONTROL ESP32
Equipo: Baño ultrasónico modificado + bomba + 4 válvulas 3-vías + aire comprimido + ultrasonidos.
Fases: Remojo + Ciclos automáticos (bombeo + aire + ultrasonidos, rotando válvulas).
Parámetros de receta (tabla editable en Dashboard):


























CicloTiempo bombeo (s)Potencia bomba (%)Tiempo aire (s)Tiempo ultrasonidos (s)130601015...............
Número de ciclos y válvulas activas (1-4): configurables.
Monitorización: kg PLA disuelto acumulado (alerta cuando supera límite).
OP004 – Desbaste (manual con temporizadores)
Objetivo: Eliminar residuos gruesos con agua desionizada + aire.
Datos: tiempos limpieza externa e interna por puerto.
OP005 – Aclarado – CONTROL ESP32
Equipo: Baño ultrasónico modificado con vacío ligero.
Operario: llena baño manualmente, conecta puertos, pulsa “iniciar ciclo”.
Señal luminosa: indica cuándo cambiar puertos manualmente.
Receta (tabla editable en Dashboard):





























CicloTipo (AGUA / ACÉTICO)Duración bomba (s)Potencia bomba (%)Duración aire (s)Duración ultrasonidos (s)1AGUA4570820..................
Número de ciclos: configurable.
Datos registrados: SN, receta usada, valores reales de cada ciclo, inicio/fin, OK/NOK, observaciones.
OP006 – Secado Molde – CONTROL ESP32 (misma máquina que OP010)
Equipo: Campana vacío 10-15 L + 2 modos de aire (caliente suave + purga fuerte) + Venturi + control temperatura.
Recomendación técnica (temperatura): El ESP32 ejecuta PID interno. Node-RED solo envía la consigna (60-70 °C).
Receta (tabla editable en Dashboard):





















CicloPulsos purgaTiempo calentamiento (min)Temp objetivo (°C)Tiempo Venturi (min)Tiempo vacío (min)1101565210
OP007 – Alisado (en definición: vapores o inmersión acetona)
Receta: tabla editable con tiempos, volumen acetona, ciclos de vacío/secado.
OP008 – Inyección (manual con campana vacío)
Datos adicionales: cantidad preparada, cantidad remanente, material usado, OK/NOK, observaciones.
OP009 – Disolución Molde (acetona) – CONTROL ESP32
Similar a OP003. Receta tabla editable.
OP010 – Extracción acetona – MISMA MÁQUINA QUE OP006
Usa la misma receta de secado adaptada.
OP011 – Inspección (manual)
Registro de defectos, fotos, OK/NOK final.

6. Interfaz Única del Operario (Tablet)

Seleccionar SN
Elegir operación (lista secuencial)
Botón “INICIAR” → temporizador automático
Al finalizar: OK/NOK + observaciones + consumibles
Todas las máquinas con ESP32 tienen teclado numérico para introducir SN rápidamente.


7. Simulación Obligatoria en Wokwi

5 proyectos Wokwi simultáneos.
Todos conectados al mismo broker Mosquitto local (IP 192.168.x.x).
Dashboard Node-RED viendo todo en tiempo real.


8. Instrucciones Específicas para la IA (Claude 3.5 / Grok 4 / Cursor)
Tarea 1 (primero): Diagrama Mermaid + topic tree MQTT definitivo + script SQL PostgreSQL.
Tarea 2: Código PlatformIO único para ESP32 (template).
Tarea 3: Flujos Node-RED completos (JSON).
Tarea 4: 5 proyectos Wokwi.
Tarea 5: Manual de operario + manual técnico.

9. Revisión del Proceso y Oportunidades de Mejora
Fortalezas: excelente trazabilidad y control de consumibles.
Mejoras recomendadas (prioridad):

Alta – Temperatura OP006: PID nativo en ESP32 (ya incluido en especificación).
Alta – Luces LED indicadoras en las tapas para guiar el cambio manual de puertos (OP004, OP005, OP007).
Media – Conectar Bambu Lab H2D vía MQTT en fase 2 (flujos Node-RED ya disponibles).
Media – Botón parada de emergencia físico + señal MQTT que detenga todo.
Baja / Futura – Integración automática con slicer Bambu Studio para cantidades PLA/ABS.


10. Próximos Pasos Recomendados

Crear repositorio GitHub.
Ejecutar Tarea 1 con IA.
Simular 1 máquina en Wokwi.
Desarrollar las 4 máquinas ESP32.
Pasar a hardware real.


Fin del documento – Versión 1.1
