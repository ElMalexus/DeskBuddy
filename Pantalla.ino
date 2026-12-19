#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>

extern Adafruit_ST7789 tft;

extern float rawCPU, rawRAM;
extern String valorCPU, valorRAM, valorServicios;
extern int estadosServicios[];
extern int estadosVMs[];
extern bool estamosEnDashboard();
extern String commandStatusText;

namespace {
constexpr uint16_t rgb565(uint8_t red, uint8_t green, uint8_t blue) {
  return static_cast<uint16_t>(((red & 0xF8) << 8) | ((green & 0xFC) << 3) | (blue >> 3));
}
constexpr uint16_t UI_BACKGROUND = rgb565(0x10, 0x18, 0x20);
constexpr uint16_t UI_PANEL = rgb565(0x19, 0x26, 0x30);
constexpr uint16_t UI_BORDER = rgb565(0x37, 0x50, 0x5D);
constexpr uint16_t UI_CYAN = rgb565(0x55, 0xDE, 0xD2);
constexpr uint16_t UI_GREEN = rgb565(0x55, 0xD6, 0x8B);
constexpr uint16_t UI_ORANGE = rgb565(0xFF, 0xB4, 0x54);
constexpr uint16_t UI_RED = rgb565(0xFF, 0x5C, 0x67);
constexpr uint16_t UI_MUTED = rgb565(0x91, 0xA4, 0xB0);
constexpr uint16_t UI_TEXT = rgb565(0xE5, 0xEF, 0xF3);
constexpr uint16_t UI_SELECTED = rgb565(0x22, 0x3B, 0x45);
constexpr size_t TFT_VALUE_CACHE_SIZE = 257;
char cpuCache[TFT_VALUE_CACHE_SIZE], ramCache[TFT_VALUE_CACHE_SIZE], servicesCache[TFT_VALUE_CACHE_SIZE];
char systemCache[3][TFT_VALUE_CACHE_SIZE], detailsCache[4][TFT_VALUE_CACHE_SIZE];
bool cpuCacheValid = false, ramCacheValid = false, servicesCacheValid = false;
bool systemCacheValid[3] = {false, false, false}, detailsCacheValid[4] = {false, false, false, false};
bool connectionCacheValid = false, cachedWifi = false, cachedMqtt = false;
char cachedBackendStatus[16];
char commandCache[TFT_VALUE_CACHE_SIZE];
bool commandCacheValid = false;

void drawHeader(const char* title, const char* section) {
  tft.fillRect(0, 0, 320, 42, UI_PANEL);
  tft.fillRect(0, 0, 4, 42, UI_CYAN);
  tft.setTextWrap(false);
  tft.setTextSize(2); tft.setTextColor(UI_TEXT, UI_PANEL);
  tft.setCursor(12, 8); tft.print(title);
  tft.setTextSize(1); tft.setTextColor(UI_CYAN, UI_PANEL);
  tft.setCursor(258, 14); tft.print(section);
  tft.drawFastHLine(10, 41, 300, UI_BORDER);
}

void drawPanel(int x, int y, int width, int height, uint16_t accent) {
  tft.fillRect(x, y, width, height, UI_PANEL);
  tft.drawRect(x, y, width, height, UI_BORDER);
  tft.fillRect(x, y, 3, height, accent);
}

bool changedValue(const String& value, char* cache, bool& valid) {
  if (valid && strcmp(value.c_str(), cache) == 0) return false;
  const size_t length = value.length();
  if (length >= TFT_VALUE_CACHE_SIZE) return false;
  memcpy(cache, value.c_str(), length + 1);
  valid = true;
  return true;
}

void drawCachedMetric(const String& value, char* cache, bool& valid, int x, int y, int width, int height,
                      uint8_t textSize, uint16_t textColor = UI_TEXT) {
  if (!changedValue(value, cache, valid)) return;
  tft.fillRect(x, y, width, height, UI_PANEL);
  tft.setTextSize(textSize); tft.setTextColor(textColor, UI_PANEL); tft.setCursor(x, y); tft.print(value);
}
}  // namespace

String detalleCPU = "--";
String detalleRAM = "--";
String detalleNet = "--";
String detalleIP = "--";
String sysUptime = "--";
String sysLoad = "--";
String sysDisk = "--";

String menuMain[] = {"1. Services", "2. VM Control", "3. System"};
String menuServicios[] = {"Jellyfin", "MeTube", "Portainer", "Home Assistant", "qBittorrent", "Prowlarr", "Sonarr", "Radarr", "Bazarr"};
String menuVMs[] = {"alex-ubuntuserver"};
String menuAcciones[] = {"Start", "Stop", "Restart", "Details"};
String menuAccionesVM[] = {"Stop", "Restart", "Details"};
String menuConfirm[] = {"Confirm", "Cancel"};

int opcionAnterior = -1, ventanaInicio = 0;
const int maxItemsVisibles = 6;
bool layoutDibujado = false; 


void limpiarPantalla() { 
  tft.fillScreen(UI_BACKGROUND);
  opcionAnterior = -1; 
  layoutDibujado = false;
  cpuCacheValid = ramCacheValid = servicesCacheValid = false;
  for (int i = 0; i < 3; ++i) systemCacheValid[i] = false;
  for (int i = 0; i < 4; ++i) detailsCacheValid[i] = false;
  connectionCacheValid = false;
  commandCacheValid = false;
}

void dibujarLista(const char* titulo, String opciones[], int total, int seleccion, int estados[]) {
  if (seleccion == opcionAnterior) return; 

  if (opcionAnterior == -1) {
    ventanaInicio = 0;
    drawHeader(titulo, "MENU");
    tft.fillRect(0, 42, 320, 198, UI_BACKGROUND);
  }
  
  if (seleccion < ventanaInicio) { 
      ventanaInicio = seleccion; tft.fillRect(0, 42, 320, 198, UI_BACKGROUND);
  } else if (seleccion >= ventanaInicio + maxItemsVisibles) { 
      ventanaInicio = seleccion - maxItemsVisibles + 1; tft.fillRect(0, 42, 320, 198, UI_BACKGROUND);
  }

  for (int i = 0; i < maxItemsVisibles; i++) {
    int id = ventanaInicio + i; if (id >= total) break;
    const int rowY = 54 + i * 27;
    const bool selected = id == seleccion;
    const uint16_t rowColor = selected ? UI_SELECTED : UI_BACKGROUND;
    tft.fillRect(8, rowY, 304, 25, rowColor);
    if (selected) tft.fillRect(8, rowY, 3, 25, UI_CYAN);
    tft.setTextSize(2);
    tft.setTextColor(selected ? UI_CYAN : UI_TEXT, rowColor);
    tft.setCursor(20, rowY + 5); tft.print(opciones[id]);

    if (estados != NULL) {
      const int statusY = rowY + 12;
      if (estados[id] == 1) tft.fillCircle(298, statusY, 5, UI_GREEN);
      else if (estados[id] == 0) { tft.fillCircle(298, statusY, 5, rowColor); tft.drawCircle(298, statusY, 5, UI_RED); }
      else {
        tft.fillCircle(298, statusY, 5, rowColor);
        tft.drawCircle(298, statusY, 5, estados[id] == -1 ? UI_ORANGE : UI_MUTED);
      }
    }
  }
  tft.drawFastHLine(10, 220, 300, UI_BORDER);
  tft.setTextSize(1); tft.setTextColor(UI_MUTED, UI_BACKGROUND);
  tft.setCursor(12, 226); tft.print("TURN  SELECT  BACK");
  opcionAnterior = seleccion;
}

void drawUsageCard(int y, const char* label, const String& value, float rawValue,
                   char* cache, bool& cacheValid, uint16_t accent) {
  if (!changedValue(value, cache, cacheValid)) return;
  drawPanel(8, y, 304, 48, accent);
  tft.setTextSize(1); tft.setTextColor(UI_MUTED, UI_PANEL);
  tft.setCursor(18, y + 5); tft.print(label);
  tft.setTextSize(2); tft.setTextColor(UI_TEXT, UI_PANEL);
  tft.setCursor(77, y + 3); tft.print(value);
  if (value != "--" && value != "STALE" && value != "INVALID") tft.print("%");
  const int barX = 18, barY = y + 29, barWidth = 276, barHeight = 9;
  tft.fillRect(barX, barY, barWidth, barHeight, UI_BACKGROUND);
  tft.drawRect(barX, barY, barWidth, barHeight, UI_BORDER);
  if (value != "--" && value != "STALE" && value != "INVALID") {
    const int fillWidth = static_cast<int>(map(static_cast<int>(rawValue), 0, 100, 0, barWidth - 2));
    if (fillWidth > 0) tft.fillRect(barX + 1, barY + 1, fillWidth, barHeight - 2, accent);
  }
}

void actualizarNumerosDashboard() {
  drawUsageCard(76, "CPU LOAD", valorCPU, rawCPU, cpuCache, cpuCacheValid, UI_CYAN);
  drawUsageCard(130, "MEMORY", valorRAM, rawRAM, ramCache, ramCacheValid, UI_GREEN);
}

void actualizarServiciosDashboard() {
  if (!changedValue(valorServicios, servicesCache, servicesCacheValid)) return;
  drawPanel(8, 184, 304, 42, UI_ORANGE);
  tft.setTextSize(1); tft.setTextColor(UI_MUTED, UI_PANEL); tft.setCursor(18, 190); tft.print("ACTIVE SERVICES");
  tft.setTextSize(2); tft.setTextColor(UI_TEXT, UI_PANEL); tft.setCursor(188, 194); tft.print(valorServicios);
}

void actualizarEstadoConexiones(bool wifiConnected, bool mqttConnected, const String& backendStatus) {
  if (!estamosEnDashboard()) return;
  const bool wifiChanged = !connectionCacheValid || cachedWifi != wifiConnected;
  const bool mqttChanged = !connectionCacheValid || cachedMqtt != mqttConnected;
  const bool backendChanged = !connectionCacheValid || strcmp(cachedBackendStatus, backendStatus.c_str()) != 0;
  if (!wifiChanged && !mqttChanged && !backendChanged) return;
  if (wifiChanged) {
    drawPanel(8, 46, 96, 25, wifiConnected ? UI_GREEN : UI_RED);
    tft.setTextSize(1); tft.setTextColor(UI_MUTED, UI_PANEL); tft.setCursor(16, 50); tft.print("WIFI");
    tft.setTextColor(wifiConnected ? UI_GREEN : UI_RED, UI_PANEL); tft.setCursor(54, 50); tft.print(wifiConnected ? "ON" : "OFF");
  }
  if (mqttChanged) {
    drawPanel(112, 46, 96, 25, mqttConnected ? UI_GREEN : UI_RED);
    tft.setTextSize(1); tft.setTextColor(UI_MUTED, UI_PANEL); tft.setCursor(120, 50); tft.print("MQTT");
    tft.setTextColor(mqttConnected ? UI_GREEN : UI_RED, UI_PANEL); tft.setCursor(160, 50); tft.print(mqttConnected ? "ON" : "OFF");
  }
  if (backendChanged) {
    const uint16_t color = backendStatus == "ONLINE" ? UI_GREEN :
                           backendStatus == "OFFLINE" ? UI_RED : UI_ORANGE;
    drawPanel(216, 46, 96, 25, color);
    tft.setTextSize(1); tft.setTextColor(UI_MUTED, UI_PANEL); tft.setCursor(224, 50); tft.print("BACKEND");
    tft.setTextColor(color, UI_PANEL); tft.setCursor(224, 59); tft.print(backendStatus);
    const size_t length = backendStatus.length();
    if (length < sizeof(cachedBackendStatus)) memcpy(cachedBackendStatus, backendStatus.c_str(), length + 1);
  }
  cachedWifi = wifiConnected;
  cachedMqtt = mqttConnected;
  connectionCacheValid = true;
}

void dibujarDashboard() {
  if (!layoutDibujado) {
    limpiarPantalla(); layoutDibujado = true;
    drawHeader("DESKBUDDY", "SOC");
    tft.fillRect(8, 46, 304, 25, UI_BACKGROUND);
  }
  actualizarNumerosDashboard(); actualizarServiciosDashboard();
}

void iniciarPantallaTFT() { 
  SPI.begin(TFT_CLK, TFT_MISO, TFT_MOSI, TFT_CS); tft.init(240, 320); tft.setRotation(3); tft.invertDisplay(false); tft.setTextWrap(false); dibujarDashboard(); 
}

void dibujarMenuPrincipal(int s) { dibujarLista("MAIN MENU", menuMain, 3, s, NULL); }
void dibujarMenuServicios(int s) { dibujarLista("SERVICES", menuServicios, 9, s, estadosServicios); }
void dibujarMenuVMs(int s) { dibujarLista("VM CONTROL", menuVMs, 1, s, NULL); }
void dibujarMenuAcciones(int s, int id, bool vm) {
  (void)id;
  dibujarLista(vm ? "VM ACTIONS" : "DOCKER ACTIONS",
               vm ? menuAccionesVM : menuAcciones, vm ? 3 : 4, s, NULL);
}
void dibujarMenuConfirmacion(int s, int a, int id, bool vm) {
  const String& action = vm ? menuAccionesVM[a] : menuAcciones[a];
  const String& target = vm ? menuVMs[id] : menuServicios[id];
  const bool drawContext = opcionAnterior == -1;
  dibujarLista("CONFIRM ACTION?", menuConfirm, 2, s, NULL);
  if (drawContext) {
    drawPanel(8, 151, 304, 48, UI_ORANGE);
    tft.setTextSize(1); tft.setTextColor(UI_MUTED, UI_PANEL); tft.setCursor(18, 157); tft.print("ACTION");
    tft.setTextSize(2); tft.setTextColor(UI_ORANGE, UI_PANEL); tft.setCursor(18, 172); tft.print(action);
    tft.setTextSize(1); tft.setTextColor(UI_TEXT, UI_PANEL); tft.setCursor(122, 178); tft.print(target);
  }
}

void drawDetailsScreen(const char* titlePrefix, const String* serviceTitle) {
  if (!layoutDibujado) {
    limpiarPantalla(); layoutDibujado = true;
    drawHeader("DETAILS", "SHARED");
    tft.setTextSize(1); tft.setTextColor(UI_CYAN, UI_BACKGROUND); tft.setCursor(12, 48);
    tft.print(titlePrefix);
    if (serviceTitle != nullptr) tft.print(*serviceTitle);
    const char* labels[] = {"CPU", "RAM", "NET", "IP"};
    for (int i = 0; i < 4; ++i) {
      const int rowY = 64 + i * 34;
      drawPanel(8, rowY, 304, 29, i == 0 ? UI_CYAN : UI_BORDER);
      tft.setTextSize(1); tft.setTextColor(UI_MUTED, UI_PANEL);
      tft.setCursor(18, rowY + 10); tft.print(labels[i]);
    }
    tft.drawFastHLine(10, 205, 300, UI_BORDER);
    tft.setTextSize(1); tft.setTextColor(UI_MUTED, UI_BACKGROUND);
    tft.setCursor(12, 210); tft.print("Shared replies; source unconfirmed");
  }
  drawCachedMetric(detalleCPU, detailsCache[0], detailsCacheValid[0], 98, 70, 202, 18, 2);
  drawCachedMetric(detalleRAM, detailsCache[1], detailsCacheValid[1], 98, 104, 202, 18, 2);
  drawCachedMetric(detalleNet, detailsCache[2], detailsCacheValid[2], 98, 142, 202, 14, 1);
  drawCachedMetric(detalleIP, detailsCache[3], detailsCacheValid[3], 98, 176, 202, 14, 1);
  drawCachedMetric(commandStatusText, commandCache, commandCacheValid, 12, 225, 296, 12, 1, UI_ORANGE);
}

void dibujarVistaDetalles(const char* title) { drawDetailsScreen(title, nullptr); }

void dibujarMenuDetalles(int id) {
  if (id < 0 || id >= 9) return;
  drawDetailsScreen("Received details - ", &menuServicios[id]);
}

void dibujarVistaSystem() {
  if (!layoutDibujado) {
    limpiarPantalla(); layoutDibujado = true;
    drawHeader("SYSTEM", "HOST");
    const char* labels[] = {"UPTIME", "CPU LOAD AVG (1 MIN)", "ROOT HD SPACE"};
    const uint16_t accents[] = {UI_GREEN, UI_ORANGE, UI_CYAN};
    for (int i = 0; i < 3; ++i) {
      const int cardY = 50 + i * 49;
      drawPanel(8, cardY, 304, 43, accents[i]);
      tft.setTextSize(1); tft.setTextColor(UI_MUTED, UI_PANEL);
      tft.setCursor(18, cardY + 5); tft.print(labels[i]);
    }
    tft.drawFastHLine(10, 205, 300, UI_BORDER);
    tft.setTextSize(1); tft.setTextColor(UI_MUTED, UI_BACKGROUND);
    tft.setCursor(12, 211); tft.print("BACK  /  RETURN TO MENU");
  }
  drawCachedMetric(sysUptime, systemCache[0], systemCacheValid[0], 18, 68, 280, 20, 2);
  drawCachedMetric(sysLoad, systemCache[1], systemCacheValid[1], 18, 117, 280, 20, 2);
  drawCachedMetric(sysDisk, systemCache[2], systemCacheValid[2], 18, 166, 280, 20, 2);
  drawCachedMetric(commandStatusText, commandCache, commandCacheValid, 12, 226, 296, 12, 1, UI_ORANGE);
}

void mostrarMensajeFeedback(String m) {
  limpiarPantalla();
  drawHeader("COMMAND STATUS", "MQTT");
  drawPanel(8, 75, 304, 86, UI_ORANGE);
  tft.setCursor(18, 106);
  tft.setTextColor(UI_ORANGE, UI_PANEL);
  tft.setTextSize(2);
  tft.setTextWrap(true);
  tft.print(m);
  tft.setTextWrap(false);
}
