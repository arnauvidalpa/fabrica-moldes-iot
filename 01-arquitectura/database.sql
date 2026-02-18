sql-- ============================================================
--  SISTEMA DE CONTROL · FÁBRICA MOLDES 3D / CORAZONES SINTÉTICOS
--  PostgreSQL >= 14
--  Versión: 1.1  |  Fecha: 2026-02-18
-- ============================================================

-- Extensiones
CREATE EXTENSION IF NOT EXISTS "uuid-ossp";
CREATE EXTENSION IF NOT EXISTS "pgcrypto";

-- ============================================================
-- SCHEMA PRINCIPAL
-- ============================================================
CREATE SCHEMA IF NOT EXISTS fabrica;
SET search_path TO fabrica, public;

-- ============================================================
-- 1. CATÁLOGOS BASE
-- ============================================================

-- 1.1 Operarios
CREATE TABLE operarios (
    id          SERIAL PRIMARY KEY,
    codigo      VARCHAR(20)  UNIQUE NOT NULL,
    nombre      VARCHAR(100) NOT NULL,
    activo      BOOLEAN      DEFAULT TRUE,
    created_at  TIMESTAMPTZ  DEFAULT NOW()
);

-- 1.2 Referencias de piezas  (R-X-YYYY_ZZ)
CREATE TABLE referencias (
    id          SERIAL PRIMARY KEY,
    codigo      VARCHAR(30)  UNIQUE NOT NULL,   -- e.g. R-C-0001_01
    tipo        CHAR(1)      NOT NULL CHECK (tipo IN ('E','N','P','O','C')),
    descripcion TEXT,
    activo      BOOLEAN      DEFAULT TRUE,
    created_at  TIMESTAMPTZ  DEFAULT NOW()
);
COMMENT ON COLUMN referencias.tipo IS 'E=Estructural N=Neuro P=Periférico O=Otros C=Corazón';

-- 1.3 Materiales  (M-X-YYY)
CREATE TABLE materiales (
    id          SERIAL PRIMARY KEY,
    codigo      VARCHAR(20)  UNIQUE NOT NULL,   -- e.g. M-S-001
    tipo        CHAR(1)      NOT NULL CHECK (tipo IN ('S','R','I')),
    descripcion VARCHAR(200) NOT NULL,
    unidad      VARCHAR(10)  DEFAULT 'kg',
    activo      BOOLEAN      DEFAULT TRUE,
    created_at  TIMESTAMPTZ  DEFAULT NOW()
);
COMMENT ON COLUMN materiales.tipo IS 'S=Silicona R=Resina I=Impresión';

-- 1.4 Máquinas / Estaciones
CREATE TABLE maquinas (
    id          SERIAL PRIMARY KEY,
    op_codigo   VARCHAR(10)  UNIQUE NOT NULL,   -- OP003, OP005, OP006, OP009
    nombre      VARCHAR(100) NOT NULL,
    tiene_esp32 BOOLEAN      DEFAULT FALSE,
    ip_mqtt     VARCHAR(50),
    descripcion TEXT,
    activo      BOOLEAN      DEFAULT TRUE
);

INSERT INTO maquinas (op_codigo, nombre, tiene_esp32) VALUES
  ('OP001','Fabricación Molde (Impresora 3D)',  FALSE),
  ('OP002','Fresado / Corte CNC',               FALSE),
  ('OP003','Disolución Soportes NaOH',          TRUE),
  ('OP004','Desbaste / Limpieza',               FALSE),
  ('OP005','Aclarado',                          TRUE),
  ('OP006','Secado Molde',                      TRUE),
  ('OP007','Alisado',                           FALSE),
  ('OP008','Inyección',                         FALSE),
  ('OP009','Disolución Molde (Acetona)',         TRUE),
  ('OP010','Extracción Acetona',                TRUE),   -- misma máquina que OP006
  ('OP011','Inspección Final',                  FALSE);

-- ============================================================
-- 2. ÓRDENES DE TRABAJO  (SN = timestamp al crear)
-- ============================================================
CREATE TABLE work_orders (
    id              SERIAL PRIMARY KEY,
    sn              VARCHAR(30)  UNIQUE NOT NULL,  -- serial number = timestamp string
    referencia_id   INTEGER      REFERENCES referencias(id),
    mat_inyeccion_id INTEGER     REFERENCES materiales(id),
    estado          VARCHAR(20)  DEFAULT 'ABIERTA'
                    CHECK (estado IN ('ABIERTA','EN_PROCESO','COMPLETADA','NOK','CANCELADA')),
    operario_id     INTEGER      REFERENCES operarios(id),
    created_at      TIMESTAMPTZ  DEFAULT NOW(),
    updated_at      TIMESTAMPTZ  DEFAULT NOW(),
    obs             TEXT
);
CREATE INDEX idx_wo_sn      ON work_orders(sn);
CREATE INDEX idx_wo_estado  ON work_orders(estado);
CREATE INDEX idx_wo_created ON work_orders(created_at DESC);

-- ============================================================
-- 3. LOG DE OPERACIONES  (registro de cada OP por cada SN)
-- ============================================================
CREATE TABLE operation_logs (
    id              BIGSERIAL    PRIMARY KEY,
    sn              VARCHAR(30)  NOT NULL REFERENCES work_orders(sn),
    op_codigo       VARCHAR(10)  NOT NULL,
    operario_id     INTEGER      REFERENCES operarios(id),
    receta_id       VARCHAR(30),                   -- RP-OPXXX_YY
    inicio          TIMESTAMPTZ,
    fin             TIMESTAMPTZ,
    duracion_s      INTEGER GENERATED ALWAYS AS
                    (EXTRACT(EPOCH FROM (fin - inicio))::INTEGER) STORED,
    ok              BOOLEAN,
    obs             TEXT,
    payload_json    JSONB,                         -- payload MQTT completo
    created_at      TIMESTAMPTZ  DEFAULT NOW()
);
CREATE INDEX idx_oplog_sn      ON operation_logs(sn);
CREATE INDEX idx_oplog_op      ON operation_logs(op_codigo);
CREATE INDEX idx_oplog_inicio  ON operation_logs(inicio DESC);
CREATE INDEX idx_oplog_payload ON operation_logs USING GIN (payload_json);

-- Campos específicos OP001
ALTER TABLE operation_logs
  ADD COLUMN abs_kg       NUMERIC(8,4),
  ADD COLUMN pla_kg       NUMERIC(8,4),
  ADD COLUMN mat_base_id  INTEGER REFERENCES materiales(id),
  ADD COLUMN mat_sop_id   INTEGER REFERENCES materiales(id);

-- Campos específicos OP008
ALTER TABLE operation_logs
  ADD COLUMN qty_prep_g   NUMERIC(10,2),
  ADD COLUMN qty_rem_g    NUMERIC(10,2);

-- ============================================================
-- 4. RECETAS
-- ============================================================

-- 4.1 Cabecera de receta
CREATE TABLE recipes (
    id              SERIAL       PRIMARY KEY,
    receta_id       VARCHAR(30)  UNIQUE NOT NULL,  -- RP-OP003_02
    op_codigo       VARCHAR(10)  NOT NULL,
    descripcion     TEXT,
    version_actual  INTEGER      DEFAULT 1,
    activa          BOOLEAN      DEFAULT TRUE,
    created_by      INTEGER      REFERENCES operarios(id),
    created_at      TIMESTAMPTZ  DEFAULT NOW(),
    updated_at      TIMESTAMPTZ  DEFAULT NOW()
);
CREATE INDEX idx_recipes_op ON recipes(op_codigo);

-- 4.2 Versiones de receta (inmutables, audit completo)
CREATE TABLE recipe_versions (
    id              BIGSERIAL    PRIMARY KEY,
    receta_id       VARCHAR(30)  NOT NULL REFERENCES recipes(receta_id),
    version         INTEGER      NOT NULL,
    params_json     JSONB        NOT NULL,   -- estructura completa de la receta
    changed_by      INTEGER      REFERENCES operarios(id),
    change_reason   TEXT,
    created_at      TIMESTAMPTZ  DEFAULT NOW(),
    UNIQUE (receta_id, version)
);
CREATE INDEX idx_rv_receta  ON recipe_versions(receta_id);
CREATE INDEX idx_rv_params  ON recipe_versions USING GIN (params_json);

-- Trigger: al actualizar una receta, guardar versión anterior automáticamente
CREATE OR REPLACE FUNCTION fn_versionar_receta()
RETURNS TRIGGER LANGUAGE plpgsql AS $$
BEGIN
    -- Solo si cambia params (viene del subflow Node-RED que pasa params en campo temporal)
    -- La lógica real de versioning se maneja desde Node-RED, este trigger protege integridad
    NEW.updated_at := NOW();
    NEW.version_actual := OLD.version_actual + 1;
    RETURN NEW;
END;
$$;

CREATE TRIGGER trg_versionar_receta
BEFORE UPDATE ON recipes
FOR EACH ROW
WHEN (OLD.version_actual IS NOT DISTINCT FROM NEW.version_actual)
EXECUTE FUNCTION fn_versionar_receta();

-- ============================================================
-- 5. TELEMETRÍA (time-series por máquina)
-- ============================================================
CREATE TABLE telemetry (
    id          BIGSERIAL    PRIMARY KEY,
    op_codigo   VARCHAR(10)  NOT NULL,
    sn          VARCHAR(30),
    ts          TIMESTAMPTZ  NOT NULL DEFAULT NOW(),
    data        JSONB        NOT NULL
);
CREATE INDEX idx_tel_op_ts  ON telemetry(op_codigo, ts DESC);
CREATE INDEX idx_tel_sn     ON telemetry(sn);
CREATE INDEX idx_tel_data   ON telemetry USING GIN (data);

-- Particionamiento sugerido (activar en producción):
-- ALTER TABLE telemetry PARTITION BY RANGE (ts);

-- ============================================================
-- 6. CONSUMIBLES (trazabilidad NaOH / acetona / etc.)
-- ============================================================
CREATE TABLE consumibles_log (
    id              BIGSERIAL    PRIMARY KEY,
    tipo            VARCHAR(30)  NOT NULL,   -- 'NAOH', 'ACETONA', 'AGUA_DI', 'ABS', 'PLA'
    op_codigo       VARCHAR(10),
    sn              VARCHAR(30)  REFERENCES work_orders(sn),
    cantidad        NUMERIC(10,4) NOT NULL,
    unidad          VARCHAR(10)  DEFAULT 'kg',
    acumulado       NUMERIC(10,4),           -- calculado por trigger
    limite_max      NUMERIC(10,4),
    alerta_enviada  BOOLEAN      DEFAULT FALSE,
    ts              TIMESTAMPTZ  DEFAULT NOW(),
    obs             TEXT
);
CREATE INDEX idx_cons_tipo ON consumibles_log(tipo, ts DESC);

-- ============================================================
-- 7. AUDIT LOG UNIVERSAL
-- ============================================================
CREATE TABLE audit_log (
    id          BIGSERIAL    PRIMARY KEY,
    tabla       VARCHAR(50)  NOT NULL,
    operacion   VARCHAR(10)  NOT NULL CHECK (operacion IN ('INSERT','UPDATE','DELETE')),
    pk_valor    TEXT,
    datos_antes JSONB,
    datos_despues JSONB,
    usuario_db  VARCHAR(100) DEFAULT current_user,
    app_user    VARCHAR(100),                -- operario desde Node-RED
    ts          TIMESTAMPTZ  DEFAULT NOW()
);
CREATE INDEX idx_audit_tabla ON audit_log(tabla, ts DESC);
CREATE INDEX idx_audit_ts    ON audit_log(ts DESC);

-- Función de audit genérica
CREATE OR REPLACE FUNCTION fn_audit_log()
RETURNS TRIGGER LANGUAGE plpgsql AS $$
BEGIN
    IF TG_OP = 'INSERT' THEN
        INSERT INTO audit_log(tabla, operacion, pk_valor, datos_despues)
        VALUES (TG_TABLE_NAME, 'INSERT', NEW.id::TEXT, to_jsonb(NEW));
        RETURN NEW;
    ELSIF TG_OP = 'UPDATE' THEN
        INSERT INTO audit_log(tabla, operacion, pk_valor, datos_antes, datos_despues)
        VALUES (TG_TABLE_NAME, 'UPDATE', NEW.id::TEXT, to_jsonb(OLD), to_jsonb(NEW));
        RETURN NEW;
    ELSIF TG_OP = 'DELETE' THEN
        INSERT INTO audit_log(tabla, operacion, pk_valor, datos_antes)
        VALUES (TG_TABLE_NAME, 'DELETE', OLD.id::TEXT, to_jsonb(OLD));
        RETURN OLD;
    END IF;
END;
$$;

-- Aplicar audit a tablas críticas
CREATE TRIGGER audit_work_orders
AFTER INSERT OR UPDATE OR DELETE ON work_orders
FOR EACH ROW EXECUTE FUNCTION fn_audit_log();

CREATE TRIGGER audit_recipes
AFTER INSERT OR UPDATE OR DELETE ON recipes
FOR EACH ROW EXECUTE FUNCTION fn_audit_log();

CREATE TRIGGER audit_recipe_versions
AFTER INSERT ON recipe_versions
FOR EACH ROW EXECUTE FUNCTION fn_audit_log();

CREATE TRIGGER audit_operation_logs
AFTER INSERT OR UPDATE ON operation_logs
FOR EACH ROW EXECUTE FUNCTION fn_audit_log();

-- ============================================================
-- 8. ALERTAS SISTEMA
-- ============================================================
CREATE TABLE alertas (
    id          BIGSERIAL    PRIMARY KEY,
    origen      VARCHAR(20)  NOT NULL,   -- 'OP003', 'OP006', 'SISTEMA'
    nivel       VARCHAR(10)  NOT NULL CHECK (nivel IN ('INFO','WARN','CRIT')),
    codigo      VARCHAR(30),
    mensaje     TEXT         NOT NULL,
    resuelta    BOOLEAN      DEFAULT FALSE,
    ts          TIMESTAMPTZ  DEFAULT NOW(),
    ts_resuelta TIMESTAMPTZ
);
CREATE INDEX idx_alertas_nivel  ON alertas(nivel, resuelta);
CREATE INDEX idx_alertas_origen ON alertas(origen, ts DESC);

-- ============================================================
-- 9. VISTAS ÚTILES
-- ============================================================

-- 9.1 Estado actual de cada orden
CREATE VIEW v_estado_ordenes AS
SELECT
    wo.sn,
    r.codigo       AS referencia,
    m.codigo       AS material_inyeccion,
    wo.estado,
    wo.created_at  AS inicio_fabricacion,
    (SELECT op_codigo FROM operation_logs
     WHERE sn = wo.sn ORDER BY inicio DESC LIMIT 1) AS ultima_op,
    (SELECT fin FROM operation_logs
     WHERE sn = wo.sn ORDER BY inicio DESC LIMIT 1) AS fin_ultima_op,
    (SELECT ok FROM operation_logs
     WHERE sn = wo.sn ORDER BY inicio DESC LIMIT 1) AS ok_ultima_op
FROM work_orders wo
LEFT JOIN referencias r  ON r.id = wo.referencia_id
LEFT JOIN materiales  m  ON m.id = wo.mat_inyeccion_id;

-- 9.2 Acumulado NaOH por lote de disolución
CREATE VIEW v_naoh_estado AS
SELECT
    SUM(cantidad)    AS kg_acumulado,
    MAX(limite_max)  AS kg_limite,
    ROUND(SUM(cantidad) / NULLIF(MAX(limite_max),0) * 100, 1) AS porcentaje,
    COUNT(DISTINCT sn) AS piezas_procesadas
FROM consumibles_log
WHERE tipo = 'NAOH'
  AND ts > (SELECT COALESCE(MAX(ts), '1970-01-01') 
            FROM consumibles_log 
            WHERE tipo = 'NAOH' AND obs = 'RESET_BAÑO');

-- 9.3 Histórico de versiones de receta legible
CREATE VIEW v_recipe_history AS
SELECT
    rv.receta_id,
    rv.version,
    r.descripcion,
    rv.params_json,
    op.nombre   AS modificado_por,
    rv.change_reason,
    rv.created_at
FROM recipe_versions rv
JOIN recipes   r  ON r.receta_id = rv.receta_id
LEFT JOIN operarios op ON op.id = rv.changed_by
ORDER BY rv.receta_id, rv.version DESC;

-- 9.4 KPIs por operación (último mes)
CREATE VIEW v_kpi_operaciones AS
SELECT
    op_codigo,
    COUNT(*)                                         AS total,
    COUNT(*) FILTER (WHERE ok = TRUE)                AS ok_count,
    COUNT(*) FILTER (WHERE ok = FALSE)               AS nok_count,
    ROUND(AVG(duracion_s)/60.0, 1)                   AS avg_duracion_min,
    ROUND(COUNT(*) FILTER (WHERE ok = TRUE)::NUMERIC
          / NULLIF(COUNT(*),0) * 100, 1)             AS tasa_ok_pct
FROM operation_logs
WHERE inicio > NOW() - INTERVAL '30 days'
GROUP BY op_codigo
ORDER BY op_codigo;

-- ============================================================
-- 10. FUNCIÓN: Generar SN (serial number basado en timestamp)
-- ============================================================
CREATE OR REPLACE FUNCTION fn_generar_sn()
RETURNS VARCHAR LANGUAGE sql AS $$
    SELECT TO_CHAR(NOW(), 'YYYYMMDDHHMMSS') || 
           LPAD((EXTRACT(MILLISECONDS FROM NOW())::INTEGER)::TEXT, 3, '0');
$$;

-- ============================================================
-- 11. DATOS INICIALES DE EJEMPLO
-- ============================================================
INSERT INTO operarios (codigo, nombre) VALUES
  ('OP-001', 'Admin Sistema'),
  ('OP-002', 'Operario A'),
  ('OP-003', 'Operario B');

INSERT INTO referencias (codigo, tipo, descripcion) VALUES
  ('R-C-0001_01', 'C', 'Corazón sintético v1 - ventrículo izquierdo'),
  ('R-C-0002_01', 'C', 'Corazón sintético v1 - bicameral completo'),
  ('R-E-0001_01', 'E', 'Componente estructural prototipo A');

INSERT INTO materiales (codigo, tipo, descripcion) VALUES
  ('M-S-001', 'S', 'Silicona Shore 20A biocompatible'),
  ('M-S-002', 'S', 'Silicona Shore 40A'),
  ('M-R-001', 'R', 'Resina epoxy transparente'),
  ('M-I-001', 'I', 'ABS - filamento impresión base'),
  ('M-I-002', 'I', 'PLA - filamento soporte soluble');

-- Recetas de ejemplo
INSERT INTO recipes (receta_id, op_codigo, descripcion, created_by) VALUES
  ('RP-OP003_01', 'OP003', 'Disolución NaOH estándar - 3 ciclos', 1),
  ('RP-OP005_01', 'OP005', 'Aclarado agua + ácido acético - 2 ciclos', 1),
  ('RP-OP006_01', 'OP006', 'Secado estándar 65°C - 3 ciclos', 1),
  ('RP-OP009_01', 'OP009', 'Disolución acetona ABS - fase 1+2', 1),
  ('RP-OP010_01', 'OP010', 'Extracción acetona post-disolución', 1);

INSERT INTO recipe_versions (receta_id, version, params_json, changed_by, change_reason) VALUES
  ('RP-OP003_01', 1, '{
    "naoh_kg_max_por_litro": 0.08,
    "num_valvulas": 4,
    "ciclos": [
      {"t_bombeo_s": 30, "bomba_pct": 80, "t_aire_s": 10, "t_us_s": 20},
      {"t_bombeo_s": 45, "bomba_pct": 60, "t_aire_s": 15, "t_us_s": 30},
      {"t_bombeo_s": 30, "bomba_pct": 100,"t_aire_s": 5,  "t_us_s": 20}
    ]
  }', 1, 'Versión inicial'),

  ('RP-OP005_01', 1, '{
    "ciclos": [
      {"t_bomba_s": 60, "bomba_pct": 70, "t_aire_s": 20, "t_us_s": 40, "tipo": "AGUA"},
      {"t_bomba_s": 45, "bomba_pct": 60, "t_aire_s": 15, "t_us_s": 30, "tipo": "ACIDO_ACETICO"}
    ]
  }', 1, 'Versión inicial'),

  ('RP-OP006_01', 1, '{
    "ciclos": [
      {"fase": "PURGA",       "n_pulsos": 10, "t_purga_ms": 500},
      {"fase": "CALENTAMIENTO","t_calor_s": 900, "temp_sp": 65.0},
      {"fase": "VACIO",       "t_venturi_s": 120, "t_vacio_s": 600}
    ],
    "repeticiones": 3
  }', 1, 'Versión inicial'),

  ('RP-OP009_01', 1, '{
    "t_ciclo_h": 4,
    "fases": [
      {"num": 1, "desc": "Disolución externa ABS", "us_on": true,  "bomba_on": true},
      {"num": 2, "desc": "Disolución interna ABS", "us_on": true,  "bomba_on": true},
      {"num": 3, "desc": "Destilado - recuperación acetona", "us_on": false, "bomba_on": false}
    ]
  }', 1, 'Versión inicial'),

  ('RP-OP010_01', 1, '{
    "ciclos": [
      {"fase": "PURGA",       "n_pulsos": 10, "t_purga_ms": 500},
      {"fase": "CALENTAMIENTO","t_calor_s": 1200, "temp_sp": 50.0},
      {"fase": "VACIO",       "t_venturi_s": 120, "t_vacio_s": 900}
    ],
    "repeticiones": 4
  }', 1, 'Versión inicial para extracción acetona');

-- ============================================================
-- FIN DEL SCRIPT SQL v1.1
-- ============================================================
