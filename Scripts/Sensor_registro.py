import re
import sys
import time
from datetime import datetime
import serial
from serial import SerialException

PUERTO = "COM7"               # Ajusta a tu puerto COM si cambia en Windows
BAUDIOS = 115200              # Debe coincidir con Serial.begin(115200) del ESP32
RESUMEN_CADA_N_MUESTRAS = 10  # Muestra un resumen de verificación cada 10 lecturas

# Coincide con:
# [CALENTANDO - 45s] ADC: 1320 | Voltaje en D34: 1.06 V
# [LISTO] ADC: 1580 | Nivel: 24% | Voltaje en D34: 1.27 V | Estado: LEVE (21-40%)
# [LISTO] ADC: 1580 | Voltaje en D34: 1.27 V | Estado: LEVE (21-40%)
PATRON = re.compile(
    r"^\[(?P<fase>[^\]]+)\]\s+ADC:\s+(?P<adc>\d+)"
    r"(?:\s+\|\s+Nivel:\s+(?P<nivel>\d+)%)?"
    r"\s+\|\s+Voltaje en D34:\s+(?P<voltaje>[0-9.]+)\s+V"
    r"(?:\s+\|\s+Estado:\s+(?P<estado>.+))?$"
)


def main():
    lecturas_ok = 0
    lineas_crudas = 0
    ultimo_dato_ts = time.monotonic()

    print("=== Monitor de Consola MQ-5 (Solo pantalla, sin CSV) ===")
    print(f"Puerto : {PUERTO} @ {BAUDIOS} baudios")
    print("-" * 58)

    try:
        ser = serial.Serial(PUERTO, BAUDIOS, timeout=2)
    except SerialException as exc:
        print(f"[ERROR] No se pudo abrir {PUERTO}: {exc}")
        print("Cierra el Monitor Serie de Arduino IDE u otro programa que use el puerto.")
        sys.exit(1)

    print(f"[OK] Conectado a {PUERTO}. Mostrando lecturas en vivo... (Ctrl + C para salir)")

    with ser:
        try:
            while True:
                raw_bytes = ser.readline()
                if not raw_bytes:
                    if time.monotonic() - ultimo_dato_ts >= 6.0:
                        print("[AVISO] Sin datos recientes en el puerto serie.")
                        ultimo_dato_ts = time.monotonic()
                    continue

                ultimo_dato_ts = time.monotonic()
                linea = raw_bytes.decode("utf-8", errors="replace").strip()
                if not linea:
                    continue

                hora = datetime.now().strftime("%H:%M:%S")
                coincidencia = PATRON.match(linea)

                if coincidencia:
                    datos = coincidencia.groupdict()
                    adc = int(datos["adc"])
                    voltaje = float(datos["voltaje"])
                    nivel_txt = f"{datos['nivel']}%" if datos["nivel"] is not None else "N/A"
                    estado_txt = datos["estado"] if datos["estado"] is not None else datos["fase"]

                    lecturas_ok += 1
                    print(
                        f"[{hora}] #{lecturas_ok:04d} | Fase: {datos['fase']} | "
                        f"ADC: {adc:4d} | Nivel: {nivel_txt:>4} | "
                        f"D34: {voltaje:.2f} V | {estado_txt}"
                    )

                    if lecturas_ok % RESUMEN_CADA_N_MUESTRAS == 0:
                        print(
                            f"   >>> VERIFICACIÓN: {lecturas_ok} lecturas recibidas "
                            f"(última: ADC={adc}, Nivel={nivel_txt}, {voltaje:.2f} V)"
                        )
                else:
                    lineas_crudas += 1
                    print(f"[{hora}] [RAW #{lineas_crudas}] {linea}")

        except KeyboardInterrupt:
            print("\n" + "-" * 58)
            print("Monitoreo detenido por el usuario.")
            print(f"Lecturas reconocidas  : {lecturas_ok}")
            print(f"Otras líneas recibidas: {lineas_crudas}")


if __name__ == "__main__":
    main()