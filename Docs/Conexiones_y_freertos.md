# Conexiones de Hardware y Arquitectura FreeRTOS

## 1. Conexiones de hardware

### Sensor MQ-5 (Entrada analógica atenuada)
- **Salida analógica (`AO`):** Conectada a un divisor resistivo (`10 kΩ` / `20 kΩ`) hacia **`D34` (`GPIO34`)** para adaptar el rango de lectura al ADC del ESP32.
- **Alimentación y tierra:** `VCC`/`VIN` según el módulo y `GND` unido a la tierra común del sistema.

### Barra progresiva de 5 LEDs (sin buzzer)
Cada LED lleva su resistencia limitadora en serie y cátodo a `GND`:
- **LED Azul (`0–20 %` y parpadeo en calentamiento):** `D13` (`GPIO13`)
- **LED Verde 1 (`21–40 %`):** `D14` (`GPIO14`)
- **LED Verde 2 (`41–60 %`):** `D27` (`GPIO27`)
- **LED Naranja (`61–80 %`):** `D26` (`GPIO26`)
- **LED Rojo (`81–100 %`, parpadeo en alerta crítica):** `D25` (`GPIO25`)

### Display LCD 16x2 en modo paralelo (4 bits)
- **Señales de control y datos (`LiquidCrystal`):**
  - `RS` → `D23` (`GPIO23`)
  - `E` → `D22` (`GPIO22`)
  - `D4` → `D21` (`GPIO21`)
  - `D5` → `D19` (`GPIO19`)
  - `D6` → `D18` (`GPIO18`)
  - `D7` → `D5` (`GPIO5`)
- **Energía, contraste y retroiluminación:**
  - `VSS` (`pin 1`), `RW` (`pin 5`) y `K` (`pin 16`) a `GND`
  - `VDD` (`pin 2`) a alimentación
  - `V0` (`pin 3`) al cursor central del potenciómetro de contraste
  - `A` (`pin 15`) a positivo con resistencia limitadora

---

## 2. Calibración y lógica de umbrales
- **Línea base de referencia:** `ADC_BASE = 1250`
- **Umbral de alerta máxima:** `ADC_MAX_ALERTA = 2200`
- **Histéresis:** Banda de `3 %` al descender en los umbrales intermedios para evitar parpadeos constantes cerca del límite.
- **Salida serie:** `115200` baudios (`[CALENTANDO - XXs] ...` y `[LISTO] ADC: ... | Nivel: ...% | Voltaje en D34: ... V | Estado: ...`).

---

## 3. Arquitectura FreeRTOS (`xTaskCreate`)
El firmware divide la ejecución en cuatro tareas concurrentes:

| Tarea | Función | Prioridad | Pila (`usStackDepth`) | Responsabilidad principal |
| :--- | :--- | :---: | :---: | :--- |
| `SensorMQ5` | `tareaSensorMQ5` | `3` | `3072` | Lee promedio ADC en `D34`, calcula voltaje y porcentaje, controla calentamiento y envía datos por `Serial`. |
| `BarraLEDs` | `tareaBarraLeds` | `2` | `2048` | Actualiza los LEDs de estado/nivel aplicando histéresis de `3 %`. |
| `DisplayLCD` | `tareaLCD` | `2` | `2560` | Refresca ambas líneas del LCD 16x2 en modo 4 bits. |
| `AlertaCritica` | `tareaAlertaCritica` | `1` | `1536` | Hace parpadear el LED rojo (`D25`) mediante `pvParameters` (`ConfigAlerta`) cuando el nivel supera `80 %` tras el calentamiento. |

### Sincronización y control de tareas
- **Mutex:** `mutexEstado`, `mutexLCD` y `mutexSerial` protegen el acceso concurrente a las variables compartidas, al display y al puerto serie.
- **Suspensión y reanudación:** `vTaskSuspend()` y `vTaskResume()` controlan la tarea de alerta crítica según el estado del sensor y el porcentaje calculado.
- **Temporización no bloqueante:** Uso de `vTaskDelay()` en lugar de bloqueos que detengan el planificador.