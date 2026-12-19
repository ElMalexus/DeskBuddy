#include <WiFi.h>
#include <espMqttClientAsync.h>
#include <SPI.h>
#include <Adafruit_NeoPixel.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <atomic>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "Config.h"

// --- Function prototypes ---
void iniciarComunicaciones();
void actualizarComunicaciones();
void leerEstadoComunicaciones(bool& wifiConnected, bool& mqttConnected);
void procesarMensajeMqtt(const char* topic, const uint8_t* payload, size_t length);
void invalidarTelemetriaSesion();
void actualizarCaducidadTelemetria(uint32_t now);
bool estamosEnDashboard();
bool estamosEnServicios();
bool estamosEnDetalles();
bool estamosEnSystem();
void encenderAro(uint32_t color);
void iniciarPantallaTFT();
void iniciarControles();
void leerEncoder();
void dibujarDashboard();
void actualizarNumerosDashboard();
void actualizarServiciosDashboard();
void actualizarEstadoConexiones(bool wifiConnected, bool mqttConnected, const String& backendStatus);
void dibujarMenuPrincipal(int seleccion);
void dibujarMenuServicios(int seleccion);
void dibujarMenuVMs(int seleccion);
void dibujarMenuAcciones(int seleccion, int idTarget, bool vm);
void dibujarMenuConfirmacion(int seleccion, int idAccion, int idTarget, bool vm);
void dibujarMenuDetalles(int idServicio);
void dibujarVistaDetalles(const char* title);
void dibujarVistaSystem();
void limpiarPantalla();
void mostrarMensajeFeedback(String mensaje);
void resetSharedDetails();

class AsyncMqttPublisher {
 public:
  bool publish(const char* topic, const char* payload);
};

// --- Global objects ---
AsyncMqttPublisher client;
Adafruit_ST7789 tft = Adafruit_ST7789(&SPI, TFT_CS, TFT_DC, TFT_RST);
Adafruit_NeoPixel aro = Adafruit_NeoPixel(12, PIN_NEOPIXEL, NEO_GRB + NEO_KHZ800);

uint32_t COLOR_VERDE, COLOR_AZUL, COLOR_AMARILLO, COLOR_MORADO;

// Telemetry values are updated only from the Arduino loop.
float rawCPU = 0, rawRAM = 0;
String valorCPU = "--", valorRAM = "--", valorServicios = "--/9";
int estadosServicios[15] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
int estadosVMs[10] = {-1};
bool backendAvailabilityKnown = false;
bool backendAvailable = false;
String backendStatusText = "--";
String commandStatusText = "Ready";

extern String detalleCPU, detalleRAM, detalleNet, detalleIP;
extern String sysUptime, sysLoad, sysDisk;
extern int posMenu;
extern int opcionAnterior;
extern int servicioElegido;
extern bool esMenuVM;

void setup() {
  Serial.begin(115200);

  aro.begin();
  COLOR_VERDE = aro.Color(0, 150, 0);
  COLOR_AZUL = aro.Color(0, 0, 150);
  COLOR_AMARILLO = aro.Color(150, 150, 0);
  COLOR_MORADO = aro.Color(150, 0, 150);

  aro.setBrightness(4);
  encenderAro(COLOR_AZUL);

  iniciarPantallaTFT();
  iniciarControles();

  // Local hardware is ready before asynchronous network attempts begin.
  iniciarComunicaciones();
  encenderAro(COLOR_VERDE);
}

void loop() {
  actualizarComunicaciones();
  bool wifiConnected = false;
  bool mqttConnected = false;
  leerEstadoComunicaciones(wifiConnected, mqttConnected);
  actualizarEstadoConexiones(wifiConnected, mqttConnected, backendStatusText);
  leerEncoder();
}

namespace {
constexpr uint32_t TELEMETRY_MAX_AGE_MS = 15000;
// Pending: individual container statistics can become STALE; preserve this TTL until publisher cadence is verified.
constexpr size_t MAX_TELEMETRY_TEXT_BYTES = 256;
constexpr char STATUS_TOPIC_PREFIX[] = "soc/telemetry/status/";

enum class TelemetryField : uint8_t {
  Cpu, Ram, Uptime, Load, Disk, Services,
  Service0, Service1, Service2, Service3, Service4, Service5, Service6, Service7, Service8,
  Backend, DetailsCpu, DetailsRam, DetailsNet, DetailsIp, Count
};
enum class TelemetryAge : uint8_t { NotReceived, Fresh, Stale, Invalid };
struct TelemetryTimestamp { uint32_t receivedAt = 0; TelemetryAge age = TelemetryAge::NotReceived; };
TelemetryTimestamp telemetryTimestamps[static_cast<size_t>(TelemetryField::Count)]{};
size_t fieldIndex(TelemetryField field) { return static_cast<size_t>(field); }

void resetSharedDetailsInternal() {
  detalleCPU = "--";
  detalleRAM = "--";
  detalleNet = "--";
  detalleIP = "--";
  const TelemetryField detailFields[] = {
    TelemetryField::DetailsCpu, TelemetryField::DetailsRam,
    TelemetryField::DetailsNet, TelemetryField::DetailsIp
  };
  for (TelemetryField field : detailFields) {
    telemetryTimestamps[fieldIndex(field)].receivedAt = 0;
    telemetryTimestamps[fieldIndex(field)].age = TelemetryAge::NotReceived;
  }
}

void received(TelemetryField field, uint32_t now) {
  TelemetryTimestamp& timestamp = telemetryTimestamps[fieldIndex(field)];
  timestamp.receivedAt = now;
  timestamp.age = TelemetryAge::Fresh;
}

bool makeBoundedText(const uint8_t* payload, size_t length, char* output, size_t capacity) {
  if (payload == nullptr || output == nullptr || capacity == 0 || length == 0 || length >= capacity) return false;
  for (size_t i = 0; i < length; ++i) {
    const uint8_t byte = payload[i];
    if (byte == 0 || byte < 0x20 || byte == 0x7F) return false;
  }
  memcpy(output, payload, length);
  output[length] = '\0';
  return true;
}

bool parseDecimal(const char* text, float& value) {
  if (text == nullptr || *text == '\0' || *text == ' ' || *text == '\t') return false;
  const char* cursor = text;
  if (*cursor < '0' || *cursor > '9') return false;
  while (*cursor >= '0' && *cursor <= '9') ++cursor;
  if (*cursor == '.') {
    ++cursor;
    if (*cursor < '0' || *cursor > '9') return false;
    while (*cursor >= '0' && *cursor <= '9') ++cursor;
  }
  if (*cursor != '\0') return false;
  errno = 0;
  char* end = nullptr;
  const double parsed = strtod(text, &end);
  if (errno == ERANGE || end == text || *end != '\0' || !isfinite(parsed)) return false;
  const float converted = static_cast<float>(parsed);
  if (!isfinite(converted)) return false;
  value = converted;
  return true;
}

bool parsePercent(const uint8_t* payload, size_t length, bool suffixRequired, float& value, char* text, size_t capacity) {
  if (!makeBoundedText(payload, length, text, capacity)) return false;
  const size_t textLength = strlen(text);
  if (suffixRequired) {
    if (textLength < 2 || text[textLength - 1] != '%') return false;
    text[textLength - 1] = '\0';
  } else if (strchr(text, '%') != nullptr) {
    return false;
  }
  return parseDecimal(text, value) && value >= 0.0f && value <= 100.0f;
}

bool parseUptime(const char* text) {
  if (text == nullptr) return false;
  const char* cursor = text;
  if (*cursor < '0' || *cursor > '9') return false;
  while (*cursor >= '0' && *cursor <= '9') ++cursor;
  if (cursor[0] != 'd' || cursor[1] != ' ') return false;
  cursor += 2;
  if (*cursor < '0' || *cursor > '9') return false;
  while (*cursor >= '0' && *cursor <= '9') ++cursor;
  return cursor[0] == 'm' && cursor[1] == '\0';
}

bool parseServiceCount(const char* text) {
  return text != nullptr && strlen(text) == 3 && text[0] >= '0' && text[0] <= '9' && text[1] == '/' && text[2] == '9';
}

bool parseBinary(const uint8_t* payload, size_t length, bool& value) {
  if (payload == nullptr || length != 1 || (payload[0] != '0' && payload[0] != '1')) return false;
  value = payload[0] == '1';
  return true;
}

void clearFieldPresentation(TelemetryField field, const char* marker) {
  switch (field) {
    case TelemetryField::Cpu: rawCPU = 0; valorCPU = marker; break;
    case TelemetryField::Ram: rawRAM = 0; valorRAM = marker; break;
    case TelemetryField::Services: valorServicios = marker; break;
    case TelemetryField::Backend: backendAvailable = false; backendAvailabilityKnown = false; backendStatusText = marker; break;
    case TelemetryField::DetailsCpu: detalleCPU = marker; break;
    case TelemetryField::DetailsRam: detalleRAM = marker; break;
    case TelemetryField::DetailsNet: detalleNet = marker; break;
    case TelemetryField::DetailsIp: detalleIP = marker; break;
    case TelemetryField::Uptime: sysUptime = marker; break;
    case TelemetryField::Load: sysLoad = marker; break;
    case TelemetryField::Disk: sysDisk = marker; break;
    default: {
      const int statusIndex = static_cast<int>(field) - static_cast<int>(TelemetryField::Service0);
      if (statusIndex >= 0 && statusIndex < 9) estadosServicios[statusIndex] = -2;
      break;
    }
  }
}

void refreshVisibleTelemetry() {
  if (estamosEnDashboard()) { actualizarNumerosDashboard(); actualizarServiciosDashboard(); }
  else if (estamosEnServicios()) { opcionAnterior = -1; dibujarMenuServicios(posMenu); }
  else if (estamosEnDetalles()) {
    if (esMenuVM) dibujarVistaDetalles("Ubuntu VM - received details");
    else dibujarMenuDetalles(servicioElegido);
  }
  else if (estamosEnSystem()) dibujarVistaSystem();
}

void rejectSample(TelemetryField field) {
  telemetryTimestamps[fieldIndex(field)].age = TelemetryAge::Invalid;
  clearFieldPresentation(field, "INVALID");
  refreshVisibleTelemetry();
}

void expireField(TelemetryField field) {
  TelemetryTimestamp& timestamp = telemetryTimestamps[fieldIndex(field)];
  if (timestamp.age != TelemetryAge::Fresh) return;
  timestamp.age = TelemetryAge::Stale;
  clearFieldPresentation(field, "STALE");
  refreshVisibleTelemetry();
}

}  // namespace

void resetSharedDetails() { resetSharedDetailsInternal(); }

void invalidarTelemetriaSesion() {
  bool changed = false;
  for (size_t i = 0; i < fieldIndex(TelemetryField::Count); ++i) {
    if (telemetryTimestamps[i].age == TelemetryAge::Fresh) {
      telemetryTimestamps[i].age = TelemetryAge::Stale;
      clearFieldPresentation(static_cast<TelemetryField>(i), "STALE");
      changed = true;
    }
  }
  if (changed) refreshVisibleTelemetry();
}

void actualizarCaducidadTelemetria(uint32_t now) {
  for (size_t i = 0; i < fieldIndex(TelemetryField::Count); ++i) {
    const TelemetryTimestamp& timestamp = telemetryTimestamps[i];
    if (timestamp.age == TelemetryAge::Fresh && static_cast<uint32_t>(now - timestamp.receivedAt) >= TELEMETRY_MAX_AGE_MS) {
      expireField(static_cast<TelemetryField>(i));
    }
  }
}

// Payloads are parsed only in loop context and validated against the confirmed backend formats.
void procesarMensajeMqtt(const char* topic, const uint8_t* payload, size_t length) {
  if (topic == nullptr) return;
  char text[MAX_TELEMETRY_TEXT_BYTES + 1];
  const uint32_t now = millis();
  float numericValue = 0;
  bool binaryValue = false;

  if (strcmp(topic, "soc/telemetry/cpu") == 0 || strcmp(topic, "soc/telemetry/ram") == 0) {
    const bool isCpu = strcmp(topic, "soc/telemetry/cpu") == 0;
    const TelemetryField field = isCpu ? TelemetryField::Cpu : TelemetryField::Ram;
    if (length > MAX_TELEMETRY_TEXT_BYTES || !parsePercent(payload, length, false, numericValue, text, sizeof(text))) {
      rejectSample(field);
      return;
    }
    if (isCpu) {
      rawCPU = numericValue; valorCPU = text; received(TelemetryField::Cpu, now);
    } else {
      rawRAM = numericValue; valorRAM = text; received(TelemetryField::Ram, now);
    }
    if (estamosEnDashboard()) actualizarNumerosDashboard();
    return;
  }

  if (strncmp(topic, STATUS_TOPIC_PREFIX, sizeof(STATUS_TOPIC_PREFIX) - 1) == 0) {
    const char* suffix = topic + sizeof(STATUS_TOPIC_PREFIX) - 1;
    if (suffix[0] < '0' || suffix[0] > '8' || suffix[1] != '\0') return;
    const int id = suffix[0] - '0';
    const TelemetryField field = static_cast<TelemetryField>(static_cast<int>(TelemetryField::Service0) + id);
    if (length > MAX_TELEMETRY_TEXT_BYTES || !parseBinary(payload, length, binaryValue)) { rejectSample(field); return; }
    const int oldStatus = estadosServicios[id];
    estadosServicios[id] = binaryValue ? 1 : 0;
    received(field, now);
    if (oldStatus != estadosServicios[id] && estamosEnServicios()) { opcionAnterior = -1; dibujarMenuServicios(posMenu); }
    return;
  }

  if (strcmp(topic, "soc/telemetry/vm/0") == 0) {
    if (!parseBinary(payload, length, binaryValue)) { rejectSample(TelemetryField::Backend); return; }
    backendAvailable = binaryValue;
    backendAvailabilityKnown = true;
    backendStatusText = binaryValue ? "ONLINE" : "OFFLINE";
    received(TelemetryField::Backend, now);
    return;
  }

  struct TextTopic { const char* topic; TelemetryField field; String* destination; };
  TextTopic textTopics[] = {
    {"soc/telemetry/system/uptime", TelemetryField::Uptime, &sysUptime},
    {"soc/telemetry/system/load", TelemetryField::Load, &sysLoad},
    {"soc/telemetry/system/disk", TelemetryField::Disk, &sysDisk},
    {"soc/telemetry/details/cpu", TelemetryField::DetailsCpu, &detalleCPU},
    {"soc/telemetry/details/ram", TelemetryField::DetailsRam, &detalleRAM},
    {"soc/telemetry/details/net", TelemetryField::DetailsNet, &detalleNet},
    {"soc/telemetry/details/ip", TelemetryField::DetailsIp, &detalleIP}
  };
  for (const TextTopic& entry : textTopics) {
    if (strcmp(topic, entry.topic) == 0) {
      if (length > MAX_TELEMETRY_TEXT_BYTES || !makeBoundedText(payload, length, text, sizeof(text))) {
        rejectSample(entry.field);
        return;
      }
      if (entry.field == TelemetryField::Load) {
        float loadValue = 0;
        if (!parseDecimal(text, loadValue) || loadValue < 0.0f) { rejectSample(entry.field); return; }
      } else if (entry.field == TelemetryField::Disk) {
        float diskPercent = 0;
        if (!parsePercent(payload, length, true, diskPercent, text, sizeof(text))) { rejectSample(entry.field); return; }
        const size_t numberLength = strlen(text);
        text[numberLength] = '%';
        text[numberLength + 1] = '\0';
      } else if (entry.field == TelemetryField::Uptime) {
        if (!parseUptime(text)) { rejectSample(entry.field); return; }
      }
      *entry.destination = text;
      received(entry.field, now);
      refreshVisibleTelemetry();
      return;
    }
  }

  if (strcmp(topic, "soc/telemetry/servicios") == 0) {
    if (length > MAX_TELEMETRY_TEXT_BYTES || !makeBoundedText(payload, length, text, sizeof(text)) || !parseServiceCount(text)) {
      rejectSample(TelemetryField::Services);
      return;
    }
    valorServicios = text;
    received(TelemetryField::Services, now);
    if (estamosEnDashboard()) actualizarServiciosDashboard();
  }
}

void encenderAro(uint32_t color) {
  for (int i = 0; i < 12; ++i) aro.setPixelColor(i, color);
  aro.show();
}
