/*
 * ==============================================================================
 * SISTEMA SALA AUTOMATIZADA - INACAP / ISO 27400
 * Placa: ARDUINO UNO R4 WIFI (Comunicacion Dual: Wi-Fi + USB Serial Bridge)
 * Umbral de Activacion Automatica del Ventilador: > 25.0 °C
 * Incluye: Checksum de Integridad (ISO 27000) y Buffer Offline Circular
 * ==============================================================================
 */

#include <WiFiS3.h>
#include <DHT.h>
#include <ArduinoJson.h>

// --- DEFINICION DE PINES ---
#define PIN_DHT           2   // Sensor DHT11 (Pin S)
#define TIPO_DHT          DHT11

#define PIN_LDR           A0  // Sensor LDR Fotoresistor (Pin AO)

#define PIN_LED_ROJO      8   // Semaforo - Pin R (> 25.0 °C)
#define PIN_LED_AMARILLO  9   // Semaforo - Pin Y (24.0 °C a 25.0 °C)
#define PIN_LED_VERDE     10  // Semaforo - Pin G (< 24.0 °C)

#define PIN_RELE          7   // Modulo Rele Songle (Pin IN - Activo en LOW)

// --- UMBRAL TERMICO AUTOMATICO ---
#define UMBRAL_VENTILADOR 25.0
#define MAX_BUFFER_OFFLINE 15

// --- CONFIGURACION WI-FI ---
const char* WIFI_SSID = "TuNombreDeWiFi";
const char* WIFI_PASS = "TuClaveWiFi";

// Red Wi-Fi propia del Arduino (Access Point):
const char* AP_SSID = "SALA_AUTOMATIZADA";
const char* AP_PASS = "12345678";

DHT dht(PIN_DHT, TIPO_DHT);
WiFiServer server(80);

// --- BUFFER CIRCULAR OFFLINE EN RAM ---
struct RegistroOffline {
  float temp;
  float hum;
  int ldr;
  bool fan;
  unsigned long ts;
};

RegistroOffline bufferOffline[MAX_BUFFER_OFFLINE];
int bufferIndex = 0;
int bufferCount = 0;

// --- VARIABLES GLOBALES ---
float temperatura = 24.0;
float tempAnterior = 24.0;
float humedad = 50.0;
int lecturaLdrActual = 0;
String estadoLuz = "Optimo";
bool ventiladorEncendido = false;
bool controlManualActivo = false;
int personasEstimadas = 2;

unsigned long ultimoMuestreo = 0;

// --- CALCULO DE CHECKSUM DE INTEGRIDAD (ISO 27000) ---
int calcularChecksum(float t, float h, bool fan, int ldr) {
  return (int)(t * 10.0 + 0.5) + (int)(h * 10.0 + 0.5) + (fan ? 1 : 0) + ldr;
}

void guardarEnBufferOffline() {
  bufferOffline[bufferIndex].temp = temperatura;
  bufferOffline[bufferIndex].hum = humedad;
  bufferOffline[bufferIndex].ldr = lecturaLdrActual;
  bufferOffline[bufferIndex].fan = ventiladorEncendido;
  bufferOffline[bufferIndex].ts = millis();

  bufferIndex = (bufferIndex + 1) % MAX_BUFFER_OFFLINE;
  if (bufferCount < MAX_BUFFER_OFFLINE) {
    bufferCount++;
  }
}

// --- ENVIAR TELEMETRIA POR SERIAL (USB) ---
void enviarEstadoSerial() {
  StaticJsonDocument<300> doc;
  doc["temperatura"] = temperatura;
  doc["humedad"] = humedad;
  doc["luz"] = estadoLuz;
  doc["luminosidad"] = lecturaLdrActual;
  doc["personas"] = personasEstimadas;
  doc["ventilador"] = ventiladorEncendido;
  doc["checksum"] = calcularChecksum(temperatura, humedad, ventiladorEncendido, lecturaLdrActual);
  doc["bufferCount"] = bufferCount;

  Serial.print("TELEMETRY:");
  serializeJson(doc, Serial);
  Serial.println();
}

// --- CONTROL DEL SEMAFORO FISICO ---
void actualizarSemaforo(float temp) {
  digitalWrite(PIN_LED_VERDE, LOW);
  digitalWrite(PIN_LED_AMARILLO, LOW);
  digitalWrite(PIN_LED_ROJO, LOW);

  if (temp > UMBRAL_VENTILADOR) {
    digitalWrite(PIN_LED_ROJO, HIGH);
  } else if (temp >= 24.0) {
    digitalWrite(PIN_LED_AMARILLO, HIGH);
  } else {
    digitalWrite(PIN_LED_VERDE, HIGH);
  }
}

// --- CONTROL DEL VENTILADOR VIA RELE (ACTIVO EN LOW) ---
void accionarVentilador(bool encender) {
  ventiladorEncendido = encender;
  digitalWrite(PIN_RELE, encender ? LOW : HIGH);
}

// --- LECTURA PERIODICA DE SENSORES ---
void leerSensores() {
  float t = dht.readTemperature();
  float h = dht.readHumidity();

  if (!isnan(t) && t > 0.0 && t < 80.0) {
    temperatura = t;
  }
  if (!isnan(h) && h >= 0.0 && h <= 100.0) {
    humedad = h;
  }

  lecturaLdrActual = analogRead(PIN_LDR);
  if (lecturaLdrActual < 350) {
    estadoLuz = "Optimo";
  } else if (lecturaLdrActual < 750) {
    estadoLuz = "Media";
  } else {
    estadoLuz = "Baja";
  }

  actualizarSemaforo(temperatura);

  // Regla automatica por cruce de umbral (> 25.0 °C):
  // Solo actua al cruzar el umbral, permitiendo control manual independiente en todo momento
  if (tempAnterior <= UMBRAL_VENTILADOR && temperatura > UMBRAL_VENTILADOR && !ventiladorEncendido) {
    controlManualActivo = false;
    accionarVentilador(true);
  } else if (tempAnterior > UMBRAL_VENTILADOR && temperatura <= UMBRAL_VENTILADOR && !controlManualActivo && ventiladorEncendido) {
    accionarVentilador(false);
  }
  tempAnterior = temperatura;

  guardarEnBufferOffline();
  enviarEstadoSerial();
}

// --- RECIBIR COMANDOS DESDE USB SERIAL ---
void revisarComandosSerial() {
  while (Serial.available() > 0) {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();
    if (cmd.length() == 0) continue;

    if (cmd == "FAN:1" || cmd.indexOf("\"ventilador\":true") >= 0) {
      controlManualActivo = true;
      accionarVentilador(true);
      enviarEstadoSerial();
    } else if (cmd == "FAN:0" || cmd.indexOf("\"ventilador\":false") >= 0) {
      controlManualActivo = false;
      accionarVentilador(false);
      enviarEstadoSerial();
    } else if (cmd == "STATUS" || cmd == "GET") {
      enviarEstadoSerial();
    }
  }
}

// --- SETUP INICIAL ---
void setup() {
  Serial.begin(115200);
  delay(500);

  pinMode(PIN_RELE, OUTPUT);
  accionarVentilador(false);

  pinMode(PIN_LED_ROJO, OUTPUT);
  pinMode(PIN_LED_AMARILLO, OUTPUT);
  pinMode(PIN_LED_VERDE, OUTPUT);

  dht.begin();

  digitalWrite(PIN_LED_VERDE, HIGH);
  delay(150);
  digitalWrite(PIN_LED_AMARILLO, HIGH);
  delay(150);
  digitalWrite(PIN_LED_ROJO, HIGH);
  delay(200);

  leerSensores();

  if (String(WIFI_SSID) != "TuNombreDeWiFi" && String(WIFI_SSID).length() > 0) {
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    int intentos = 0;
    while (WiFi.status() != WL_CONNECTED && intentos < 10) {
      delay(400);
      intentos++;
    }
  }

  if (WiFi.status() != WL_CONNECTED) {
    WiFi.beginAP(AP_SSID, AP_PASS);
  }

  server.begin();
  enviarEstadoSerial();
}

// --- ATENCION DE PETICIONES HTTP WI-FI ---
void atenderCliente(WiFiClient& client) {
  String peticion = "";
  String cuerpo = "";
  bool finCabeceras = false;
  bool esPost = false;
  unsigned long inicio = millis();

  while (client.connected() && (millis() - inicio < 1500)) {
    if (client.available()) {
      char c = client.read();
      if (!finCabeceras) {
        peticion += c;
        if (peticion.endsWith("\r\n\r\n")) {
          finCabeceras = true;
          if (peticion.startsWith("POST /ventilador")) {
            esPost = true;
          } else {
            break;
          }
        }
      } else if (esPost) {
        cuerpo += c;
        if (cuerpo.indexOf("}") >= 0) break;
      }
    }
  }

  if (peticion.startsWith("GET /estado")) {
    StaticJsonDocument<300> doc;
    doc["temperatura"] = temperatura;
    doc["humedad"] = humedad;
    doc["luz"] = estadoLuz;
    doc["luminosidad"] = lecturaLdrActual;
    doc["personas"] = personasEstimadas;
    doc["ventilador"] = ventiladorEncendido;
    doc["checksum"] = calcularChecksum(temperatura, humedad, ventiladorEncendido, lecturaLdrActual);
    doc["bufferCount"] = bufferCount;

    String jsonSalida;
    serializeJson(doc, jsonSalida);

    client.println("HTTP/1.1 200 OK");
    client.println("Content-Type: application/json");
    client.println("Connection: close");
    client.print("Content-Length: ");
    client.println(jsonSalida.length());
    client.println();
    client.println(jsonSalida);
  } else if (peticion.startsWith("GET /buffer")) {
    StaticJsonDocument<1024> doc;
    JsonArray arr = doc.createNestedArray("registros");
    for (int i = 0; i < bufferCount; i++) {
      JsonObject item = arr.createNestedObject();
      item["temp"] = bufferOffline[i].temp;
      item["hum"] = bufferOffline[i].hum;
      item["fan"] = bufferOffline[i].fan;
      item["ts"] = bufferOffline[i].ts;
    }
    String jsonSalida;
    serializeJson(doc, jsonSalida);
    client.println("HTTP/1.1 200 OK");
    client.println("Content-Type: application/json");
    client.println("Connection: close");
    client.print("Content-Length: ");
    client.println(jsonSalida.length());
    client.println();
    client.println(jsonSalida);
    bufferCount = 0; // Vaciar buffer tras sincronizacion
  } else if (peticion.startsWith("POST /ventilador")) {
    StaticJsonDocument<192> doc;
    deserializeJson(doc, cuerpo);

    if (doc.containsKey("ventilador")) {
      bool nuevoEstado = doc["ventilador"].as<bool>();
      controlManualActivo = nuevoEstado;
      accionarVentilador(nuevoEstado);
      enviarEstadoSerial();
    }

    client.println("HTTP/1.1 200 OK");
    client.println("Content-Type: application/json");
    client.println("Connection: close");
    client.println();
    client.println("{\"status\":\"OK\",\"ventilador\":" + String(ventiladorEncendido ? "true" : "false") + "}");
  } else {
    client.println("HTTP/1.1 404 Not Found");
    client.println("Connection: close");
    client.println();
  }

  delay(5);
  client.stop();
}

// --- BUCLE PRINCIPAL ---
void loop() {
  revisarComandosSerial();

  WiFiClient client = server.available();
  if (client) {
    atenderCliente(client);
  }

  // Muestreo de sensores cada 1.5 segundos (no bloqueante para optimizar energia)
  if (millis() - ultimoMuestreo >= 1500) {
    ultimoMuestreo = millis();
    leerSensores();
  }
}
