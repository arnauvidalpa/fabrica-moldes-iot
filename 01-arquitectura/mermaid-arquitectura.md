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
