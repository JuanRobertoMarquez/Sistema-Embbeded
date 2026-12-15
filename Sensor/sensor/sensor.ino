#include <Arduino.h>
#include <LiquidCrystal.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

// === Pines de hardware ===
const int PIN_MQ5     = 34; // D34: Entrada analógica desde divisor resistivo
const int LED_AZUL    = 13; // D13: Calentamiento / base (0 - 20%)
const int LED_VERDE_1 = 14; // D14: 21 - 40%
const int LED_VERDE_2 = 27; // D27: 41 - 60%
const int LED_NARANJA = 26; // D26: 61 - 80%
const int LED_ROJO    = 25; // D25: Alerta crítica (81 - 100%)

// LCD 16x2 en modo 4 bits: LiquidCrystal(rs, enable, d4, d5, d6, d7)
LiquidCrystal lcd(23, 22, 21, 19, 18, 5);

// === Calibración basada en datos experimentales ===
const int ADC_BASE        = 1250;
const int ADC_MAX_ALERTA  = 2200;
const float V_REF_ADC     = 3.3f;
const int ADC_MAX_CUENTAS = 4095;

// === Tiempos y muestreo ===
const unsigned long TIEMPO_CALENTAMIENTO_MS = 60000; // 60 s de estabilización
const int NUM_MUESTRAS = 20;

// === Sincronización entre tareas ===
SemaphoreHandle_t mutexEstado = NULL;
SemaphoreHandle_t mutexLCD    = NULL;
SemaphoreHandle_t mutexSerial = NULL;

volatile int ultimoADC = 0;
volatile int ultimoNivelPct = 0;
volatile float ultimoVoltaje = 0.0f;
volatile bool sensorListo = false;
volatile unsigned long tiempoRestanteSeg = 60;

TaskHandle_t handleTareaSensor = NULL;
TaskHandle_t handleTareaLeds   = NULL;
TaskHandle_t handleTareaAlerta = NULL;
TaskHandle_t handleTareaLCD    = NULL;

struct ConfigAlerta {
  int pinLed;
  TickType_t intervaloParpadeoMs;
};

ConfigAlerta cfgAlertaRoja = { LED_ROJO, 180 };

int leerPromedioADC(int pin, int muestras) {
  long suma = 0;
  for (int i = 0; i < muestras; i++) {
    suma += analogRead(pin);
    vTaskDelay(pdMS_TO_TICKS(5));
  }
  return (int)(suma / muestras);
}

const char* obtenerEtiquetaCorta(int pct) {
  if (pct > 80)      return "PELIGRO";
  else if (pct > 60) return "PRECAUC";
  else if (pct > 40) return "MODERAD";
  else if (pct > 20) return "LEVE";
  else               return "NORMAL";
}

const char* obtenerEstadoDetalle(int pct) {
  if (pct > 80)      return "PELIGRO (>80%)";
  else if (pct > 60) return "PRECAUCION (61-80%)";
  else if (pct > 40) return "MODERADO (41-60%)";
  else if (pct > 20) return "LEVE (21-40%)";
  else               return "NORMAL (0-20%)";
}

// Tarea 1: Lectura MQ-5, cálculo de nivel/voltaje y reporte por Serial
void tareaSensorMQ5(void *pvParameters) {
  (void)pvParameters;
  const TickType_t inicioTick = xTaskGetTickCount();
  const TickType_t ticksCalentamiento = pdMS_TO_TICKS(TIEMPO_CALENTAMIENTO_MS);
  const TickType_t intervaloLectura = pdMS_TO_TICKS(1000);

  for (;;) {
    int adc = leerPromedioADC(PIN_MQ5, NUM_MUESTRAS);
    float voltaje = ((float)adc / (float)ADC_MAX_CUENTAS) * V_REF_ADC;

    int pct = map(adc, ADC_BASE, ADC_MAX_ALERTA, 0, 100);
    pct = constrain(pct, 0, 100);

    TickType_t transcurrido = xTaskGetTickCount() - inicioTick;
    bool listo = (transcurrido >= ticksCalentamiento);
    unsigned long restanteSeg = listo ? 0 : ((ticksCalentamiento - transcurrido) / configTICK_RATE_HZ);

    if (xSemaphoreTake(mutexEstado, pdMS_TO_TICKS(50)) == pdTRUE) {
      ultimoADC = adc;
      ultimoNivelPct = pct;
      ultimoVoltaje = voltaje;
      sensorListo = listo;
      tiempoRestanteSeg = restanteSeg;
      xSemaphoreGive(mutexEstado);
    }

    if (handleTareaAlerta != NULL) {
      if (listo && pct > 80) {
        vTaskResume(handleTareaAlerta);
      } else {
        vTaskSuspend(handleTareaAlerta);
        digitalWrite(LED_ROJO, LOW);
      }
    }

    if (xSemaphoreTake(mutexSerial, pdMS_TO_TICKS(50)) == pdTRUE) {
      if (!listo) {
        Serial.printf("[CALENTANDO - %lus] ADC: %d | Voltaje en D34: %.2f V\n",
                      restanteSeg, adc, voltaje);
      } else {
        Serial.printf("[LISTO] ADC: %d | Nivel: %d%% | Voltaje en D34: %.2f V | Estado: %s\n",
                      adc, pct, voltaje, obtenerEstadoDetalle(pct));
      }
      xSemaphoreGive(mutexSerial);
    }

    vTaskDelay(intervaloLectura);
  }
}

// Tarea 2: Barra progresiva de 5 LEDs con histéresis (3%)
void tareaBarraLeds(void *pvParameters) {
  (void)pvParameters;
  const TickType_t intervaloLeds = pdMS_TO_TICKS(120);

  bool v1On = false;
  bool v2On = false;
  bool narOn = false;

  for (;;) {
    int pct = 0;
    bool listo = false;

    if (xSemaphoreTake(mutexEstado, pdMS_TO_TICKS(50)) == pdTRUE) {
      pct = ultimoNivelPct;
      listo = sensorListo;
      xSemaphoreGive(mutexEstado);
    }

    if (!listo) {
      digitalWrite(LED_AZUL, !digitalRead(LED_AZUL));
      digitalWrite(LED_VERDE_1, LOW);
      digitalWrite(LED_VERDE_2, LOW);
      digitalWrite(LED_NARANJA, LOW);
      v1On = v2On = narOn = false;
      vTaskDelay(pdMS_TO_TICKS(400));
    } else {
      digitalWrite(LED_AZUL, HIGH);

      if (!v1On && pct > 20)      v1On = true;
      else if (v1On && pct < 17)  v1On = false;

      if (!v2On && pct > 40)      v2On = true;
      else if (v2On && pct < 37)  v2On = false;

      if (!narOn && pct > 60)     narOn = true;
      else if (narOn && pct < 57) narOn = false;

      digitalWrite(LED_VERDE_1, v1On ? HIGH : LOW);
      digitalWrite(LED_VERDE_2, v2On ? HIGH : LOW);
      digitalWrite(LED_NARANJA, narOn ? HIGH : LOW);

      vTaskDelay(intervaloLeds);
    }
  }
}

// Tarea 3: Parpadeo en alerta crítica (> 80%)
void tareaAlertaCritica(void *pvParameters) {
  ConfigAlerta *cfg = (ConfigAlerta *)pvParameters;
  pinMode(cfg->pinLed, OUTPUT);

  for (;;) {
    digitalWrite(cfg->pinLed, !digitalRead(cfg->pinLed));
    vTaskDelay(pdMS_TO_TICKS(cfg->intervaloParpadeoMs));
  }
}

// Tarea 4: Actualización del display LCD 16x2 en modo 4 bits
void tareaLCD(void *pvParameters) {
  (void)pvParameters;
  const TickType_t intervaloLCD = pdMS_TO_TICKS(500);
  char linea1[17];
  char linea2[17];

  for (;;) {
    int adc = 0;
    int pct = 0;
    float voltaje = 0.0f;
    bool listo = false;
    unsigned long restante = 0;

    if (xSemaphoreTake(mutexEstado, pdMS_TO_TICKS(50)) == pdTRUE) {
      adc = ultimoADC;
      pct = ultimoNivelPct;
      voltaje = ultimoVoltaje;
      listo = sensorListo;
      restante = tiempoRestanteSeg;
      xSemaphoreGive(mutexEstado);
    }

    if (!listo) {
      snprintf(linea1, sizeof(linea1), "CALENTANDO %2lus ", restante);
      snprintf(linea2, sizeof(linea2), "ADC:%4d %.2fV  ", adc, voltaje);
    } else {
      snprintf(linea1, sizeof(linea1), "%-7s N:%3d%%  ", obtenerEtiquetaCorta(pct), pct);
      snprintf(linea2, sizeof(linea2), "ADC:%4d %.2fV  ", adc, voltaje);
    }

    if (xSemaphoreTake(mutexLCD, pdMS_TO_TICKS(100)) == pdTRUE) {
      lcd.setCursor(0, 0);
      lcd.print(linea1);
      lcd.setCursor(0, 1);
      lcd.print(linea2);
      xSemaphoreGive(mutexLCD);
    }

    vTaskDelay(intervaloLCD);
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);

  pinMode(LED_AZUL, OUTPUT);
  pinMode(LED_VERDE_1, OUTPUT);
  pinMode(LED_VERDE_2, OUTPUT);
  pinMode(LED_NARANJA, OUTPUT);
  pinMode(LED_ROJO, OUTPUT);

  analogReadResolution(12);
  analogSetPinAttenuation(PIN_MQ5, ADC_11db);

  lcd.begin(16, 2);
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("MQ-5 FreeRTOS   ");
  lcd.setCursor(0, 1);
  lcd.print("Iniciando...    ");

  mutexEstado = xSemaphoreCreateMutex();
  mutexLCD    = xSemaphoreCreateMutex();
  mutexSerial = xSemaphoreCreateMutex();

  if (xSemaphoreTake(mutexSerial, pdMS_TO_TICKS(100)) == pdTRUE) {
    Serial.println("=== Sistema Embebido MQ-5 + 5 LEDs + LCD 4-bit (FreeRTOS) ===");
    xSemaphoreGive(mutexSerial);
  }

  xTaskCreate(tareaSensorMQ5,     "SensorMQ5",   3072, NULL,                 3, &handleTareaSensor);
  xTaskCreate(tareaBarraLeds,     "BarraLEDs",   2048, NULL,                 2, &handleTareaLeds);
  xTaskCreate(tareaLCD,           "DisplayLCD",  2560, NULL,                 2, &handleTareaLCD);
  xTaskCreate(tareaAlertaCritica, "AlertaCrit",  1536, (void *)&cfgAlertaRoja, 1, &handleTareaAlerta);

  if (handleTareaAlerta != NULL) {
    vTaskSuspend(handleTareaAlerta);
  }
}

void loop() {
  vTaskDelay(pdMS_TO_TICKS(2000));
}