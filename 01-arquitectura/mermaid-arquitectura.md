flowchart TB
    subgraph WOKWI["🖥️ Simulación Wokwi (5 proyectos)"]
        direction TB
        ESP_OP003["ESP32 #1\nOP003 · Disolución Soportes\n(4 válvulas, bomba PWM, aire,\nultrasonidos, LCD 20x4, teclado)"]
        ESP_OP005["ESP32 #2\nOP005 · Aclarado\n(bomba PWM, aire, US,\nluz indicadora, LCD, teclado)"]
        ESP_OP006["ESP32 #3\nOP006 / OP010 · Secado / Extracción\n(PID temp, válvulas, Venturi,\npurga, LCD, teclado)"]
        ESP_OP009["ESP32 #4\nOP009 · Disolución Molde\n(US, bomba neumática,\ntemp acetona, LCD, teclado)"]
    end

    subgraph BROKER["☁️ MQTT Broker (Mosquitto local)"]
        MQTT["mosquitto:1883\nQoS 0/1 · Retain · Wildcard"]
    end

    subgraph NODERED["⚙️ Node-RED (puerto 1880)"]
        direction TB
        NR_FLOW["Flujo genérico wildcard\nfabrica/maquinas/+/+"]
        NR_RECIPES["Subflow: Gestión Recetas\n(leer / editar / versionar)"]
        NR_AUDIT["Subflow: Audit Log\n(cada cambio de estado)"]
        NR_TABLET["Subflow: API Tablet\n(OP001,002,004,007,008,011)"]
        NR_ALERTS["Subflow: Alertas\n(NaOH saturado, temp, emergencia)"]
        NR_DASHBOARD["Dashboard 2.0\n(pestañas por operación)"]
        NR_FLOW --> NR_RECIPES
        NR_FLOW --> NR_AUDIT
        NR_FLOW --> NR_TABLET
        NR_FLOW --> NR_ALERTS
        NR_FLOW --> NR_DASHBOARD
    end

    subgraph POSTGRES["🗄️ PostgreSQL (puerto 5432)"]
        direction TB
        DB_ORDERS["work_orders\n(SN, referencia, material)"]
        DB_OPS["operation_logs\n(inicio, fin, OK/NOK)"]
        DB_RECIPES["recipes + recipe_versions\n(versionado completo)"]
        DB_AUDIT["audit_log\n(trigger en toda tabla)"]
        DB_CONSUM["consumables_log\n(NaOH, ABS, PLA, acetona)"]
        DB_TELEMETRY["telemetry\n(time-series por máquina)"]
    end

    subgraph TABLET["📱 Tablet Operario (Browser)"]
        TAB_DASH["Dashboard Node-RED\nURL: http://server:1880/ui"]
        TAB_OP["Panel por Operación\n(Start/Stop, OK/NOK, Obs.)"]
        TAB_REC["Editor de Recetas\n(ui-table editable)"]
    end

    %% Conexiones
    ESP_OP003 <-->|MQTT TLS/WiFi| MQTT
    ESP_OP005 <-->|MQTT TLS/WiFi| MQTT
    ESP_OP006 <-->|MQTT TLS/WiFi| MQTT
    ESP_OP009 <-->|MQTT TLS/WiFi| MQTT

    MQTT <-->|subscribe/publish| NR_FLOW

    NR_RECIPES <-->|SQL| POSTGRES
    NR_AUDIT <-->|INSERT| POSTGRES
    NR_TABLET <-->|INSERT/SELECT| POSTGRES
    NR_FLOW <-->|telemetry INSERT| POSTGRES

    NR_DASHBOARD -->|HTTP/WebSocket| TABLET
    TAB_DASH --- TAB_OP
    TAB_DASH --- TAB_REC

    style WOKWI fill:#1a1a2e,stroke:#4a9eff,color:#fff
    style BROKER fill:#16213e,stroke:#e94560,color:#fff
    style NODERED fill:#0f3460,stroke:#e94560,color:#fff
    style POSTGRES fill:#1a1a2e,stroke:#57cc99,color:#fff
    style TABLET fill:#16213e,stroke:#f0a500,color:#fff
```

---

## 1.2 Topic Tree MQTT Definitivo
```
fabrica/
├── maquinas/
│   ├── OP003/                          ← Disolución Soportes (ESP32 #1)
│   │   ├── telemetry                   ← JSON: {sn, fase, valvulas:[1,0,0,0], bomba_pct, aire_on, us_on, naoh_kg_acum, ts}
│   │   ├── status                      ← JSON: {estado:"IDLE|RUNNING|PAUSED|ALARM", fase:1|2, ciclo_actual, ciclo_total}
│   │   ├── cmd/receta                  ← JSON: receta completa (Node-RED → ESP32)
│   │   ├── cmd/start                   ← JSON: {sn, num_valvulas}
│   │   ├── cmd/stop                    ← payload: "STOP"
│   │   ├── cmd/emergency               ← payload: "EMERGENCY"
│   │   ├── cmd/fase                    ← JSON: {fase:2}  (operario confirma conexión molde)
│   │   ├── heartbeat                   ← JSON: {ts, uptime_s, ip, rssi}
│   │   └── alarm                       ← JSON: {code, msg, ts}
│   │
│   ├── OP005/                          ← Aclarado (ESP32 #2)
│   │   ├── telemetry                   ← JSON: {sn, ciclo_actual, bomba_pct, aire_on, us_on, tipo_ciclo:"AGUA|ACIDO", ts}
│   │   ├── status                      ← JSON: {estado, ciclo_actual, ciclo_total, luz_indicadora_on}
│   │   ├── cmd/receta
│   │   ├── cmd/start                   ← JSON: {sn}
│   │   ├── cmd/stop
│   │   ├── cmd/emergency
│   │   ├── cmd/llenado                 ← JSON: {on:true|false}  (pulso manual bomba llenado)
│   │   ├── heartbeat
│   │   └── alarm
│   │
│   ├── OP006/                          ← Secado Molde + OP010 (ESP32 #3)
│   │   ├── telemetry                   ← JSON: {sn, op:"OP006|OP010", fase, temp_actual, temp_sp, pid_out, valv_calor_on, valv_purga_on, valv_venturi_on, ts}
│   │   ├── status                      ← JSON: {estado, op_activa, ciclo_actual, ciclo_total}
│   │   ├── cmd/receta
│   │   ├── cmd/start                   ← JSON: {sn, op:"OP006|OP010"}
│   │   ├── cmd/stop
│   │   ├── cmd/emergency
│   │   ├── cmd/pid_setpoint            ← JSON: {sp:65.0}
│   │   ├── heartbeat
│   │   └── alarm
│   │
│   └── OP009/                          ← Disolución Molde (ESP32 #4)
│       ├── telemetry                   ← JSON: {sn, fase:1|2|3, temp_acetona, us_on, bomba_on, duracion_ciclo_s, ts}
│       ├── status                      ← JSON: {estado, fase, ciclo_actual, ciclo_total}
│       ├── cmd/receta
│       ├── cmd/start                   ← JSON: {sn, fase}
│       ├── cmd/stop
│       ├── cmd/emergency
│       ├── cmd/nuevo_ciclo             ← payload: "CYCLE"  (operario pide otro ciclo)
│       ├── heartbeat
│       └── alarm
│
├── tablet/                             ← Operaciones sin ESP32 (desde Dashboard)
│   ├── OP001/event                     ← JSON: {sn, ref, mat_inyeccion, mat_base, mat_soporte, abs_kg, pla_kg, inicio, fin, ok, obs}
│   ├── OP002/event                     ← JSON: {sn, receta_id, inicio, fin, ok, obs}
│   ├── OP004/event                     ← JSON: {sn, t_ext_s, t_int_s, inicio, fin, ok, obs}
│   ├── OP007/event                     ← JSON: {sn, proceso:"VAPORES|INMERSION", receta_id, inicio, fin, ok, obs}
│   ├── OP008/event                     ← JSON: {sn, mat_inyeccion, qty_prep_g, qty_rem_g, inicio, fin, ok, obs}
│   └── OP011/event                     ← JSON: {sn, inicio, fin, ok, obs}
│
├── sistema/
│   ├── alertas                         ← JSON: {origen, nivel:"INFO|WARN|CRIT", msg, ts}
│   ├── heartbeat_watchdog              ← Node-RED publica si ESP lleva >60s sin heartbeat
│   └── consumibles/naoh_estado         ← JSON: {naoh_kg_acum, naoh_kg_max, porcentaje, alerta}
│
└── recetas/
    ├── OP003/activa                    ← JSON receta vigente (retain=true)
    ├── OP005/activa
    ├── OP006/activa
    └── OP009/activa
