#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>

extern Adafruit_ST7789 tft;

extern float rawCPU, rawRAM;
extern String valorCPU, valorRAM, valorServicios;
extern int estadosServicios[];
extern int estadosVMs[];

String detalleCPU = "Cargando...";
String detalleRAM = "Cargando...";
String detalleNet = "Cargando...";
String detalleIP = "Cargando...";
String sysUptime = "--";
String sysLoad = "--";
String sysDisk = "--";

String menuMain[] = {"1. Services", "2. VM Control", "3. System"};
String menuServicios[] = {"Jellyfin", "MeTube", "Portainer", "Home Assistant", "qBittorrent", "Prowlarr", "Sonarr", "Radarr", "Bazarr"};
String menuVMs[] = {"Alex-UbuntuServer"};
String menuAcciones[] = {"Start", "Stop", "Restart", "Details"};
String menuConfirm[] = {"> Yes", "> No"};

int opcionAnterior = -1, ventanaInicio = 0;
const int maxItemsVisibles = 6;
bool layoutDibujado = false; 


void limpiarPantalla() { 
  tft.fillScreen(ST77XX_BLACK); 
  opcionAnterior = -1; 
  layoutDibujado = false;
}

void dibujarLista(String titulo, String opciones[], int total, int seleccion, int estados[]) {
  if (seleccion == opcionAnterior) return; 

  if (opcionAnterior == -1) {
    ventanaInicio = 0;
    tft.fillRect(0, 0, 320, 50, ST77XX_BLACK);
    tft.setTextColor(ST77XX_CYAN, ST77XX_BLACK); tft.setTextSize(3);
    tft.setCursor(10, 15); tft.println(titulo);
    tft.drawLine(10, 45, 310, 45, ST77XX_WHITE);
    tft.fillRect(0, 50, 320, 190, ST77XX_BLACK);
  }
  
  if (seleccion < ventanaInicio) { 
      ventanaInicio = seleccion; tft.fillRect(0, 50, 320, 190, ST77XX_BLACK); 
  } else if (seleccion >= ventanaInicio + maxItemsVisibles) { 
      ventanaInicio = seleccion - maxItemsVisibles + 1; tft.fillRect(0, 50, 320, 190, ST77XX_BLACK); 
  }

  tft.setTextSize(2);
  for (int i = 0; i < maxItemsVisibles; i++) {
    int id = ventanaInicio + i; if (id >= total) break;
    if (id == seleccion) tft.setTextColor(ST77XX_BLACK, ST77XX_GREEN); else tft.setTextColor(ST77XX_WHITE, ST77XX_BLACK);
    tft.setCursor(35, 60 + (i * 25));
    String t = " " + opciones[id]; while(t.length() < 18) t += " "; tft.print(t);
    
    if (estados != NULL) {
      int y = 60 + (i * 25) + 7;
      if (estados[id] == 1) tft.fillCircle(20, y, 5, ST77XX_GREEN);
      else { tft.fillCircle(20, y, 5, ST77XX_BLACK); tft.drawCircle(20, y, 5, ST77XX_RED); }
    }
  }
  opcionAnterior = seleccion;
}

void actualizarNumerosDashboard() {
  tft.fillRect(80, 110, 240, 50, ST77XX_BLACK); tft.setTextColor(ST77XX_WHITE); tft.setTextSize(2);
  tft.setCursor(10, 110); tft.print("CPU: "); tft.drawRect(80, 110, 140, 15, ST77XX_CYAN);
  tft.fillRect(80, 110, map((int)rawCPU, 0, 100, 0, 140), 15, ST77XX_GREEN);
  tft.setCursor(230, 110); tft.print(valorCPU); tft.print("%");
  
  tft.setCursor(10, 140); tft.print("RAM: "); tft.drawRect(80, 140, 140, 15, ST77XX_CYAN);
  tft.fillRect(80, 140, map((int)rawRAM, 0, 100, 0, 140), 15, ST77XX_MAGENTA);
  tft.setCursor(230, 140); tft.print(valorRAM); tft.print("%");
}

void actualizarServiciosDashboard() {
  int serviciosActivos = 0;
  for(int i = 0; i < 9; i++) if(estadosServicios[i] == 1) serviciosActivos++;
  valorServicios = String(serviciosActivos) + "/9";

  tft.fillRect(200, 190, 100, 20, ST77XX_BLACK); tft.setTextColor(ST77XX_CYAN);
  tft.setCursor(10, 190); tft.print("Active Services: "); tft.print(valorServicios);
}

void dibujarDashboard() {
  if(!layoutDibujado) { limpiarPantalla(); layoutDibujado = true; }
  tft.setTextColor(ST77XX_WHITE); tft.setCursor(10, 20); tft.println("SOC OVERVIEW");
  tft.drawLine(10, 45, 230, 45, ST77XX_CYAN);
  tft.setCursor(10, 70); tft.setTextColor(ST77XX_GREEN); tft.println("[+] System: ONLINE");
  actualizarNumerosDashboard(); actualizarServiciosDashboard();
}

void iniciarPantallaTFT() { 
  SPI.begin(TFT_CLK, TFT_MISO, TFT_MOSI, TFT_CS); tft.init(240, 320); tft.setRotation(3); tft.invertDisplay(false); tft.setTextWrap(false); dibujarDashboard(); 
}

void dibujarMenuPrincipal(int s) { dibujarLista("MAIN MENU", menuMain, 3, s, NULL); }
void dibujarMenuServicios(int s) { dibujarLista("SERVICES", menuServicios, 9, s, estadosServicios); }
void dibujarMenuVMs(int s) { dibujarLista("VM CONTROL", menuVMs, 1, s, estadosVMs); }
void dibujarMenuAcciones(int s, int id) { dibujarLista("ACTIONS", menuAcciones, 4, s, NULL); }
void dibujarMenuConfirmacion(int s, int a, int id) { dibujarLista("CONFIRM?", menuConfirm, 2, s, NULL); }

void dibujarMenuDetalles(int id) {
  if (!layoutDibujado) {
    limpiarPantalla(); layoutDibujado = true;
    tft.setTextColor(ST77XX_CYAN); tft.setCursor(10, 15); tft.print("STATS: "); tft.println(menuServicios[id]);
    tft.drawLine(10, 45, 310, 45, ST77XX_WHITE);
    tft.setTextSize(1); tft.setTextColor(ST77XX_YELLOW); tft.setCursor(20, 220); tft.println("Presione ATRAS para salir");
  }
  // Parche anti-parpadeo: Solo repintamos el cuadro de datos
  tft.fillRect(70, 70, 200, 140, ST77XX_BLACK);
  tft.setTextSize(2); tft.setTextColor(ST77XX_WHITE); 
  tft.setCursor(20, 70); tft.print("CPU: "); tft.println(detalleCPU);
  tft.setCursor(20, 105); tft.print("RAM: "); tft.println(detalleRAM);
  tft.setCursor(20, 140); tft.print("NET: "); tft.println(detalleNet);
  tft.setCursor(20, 175); tft.print("IP:  "); tft.println(detalleIP);
}

void dibujarVistaSystem() {
  if (!layoutDibujado) {
    limpiarPantalla(); layoutDibujado = true;
    tft.fillRect(0,0,320,30,ST77XX_WHITE); tft.setTextColor(ST77XX_BLACK); tft.setCursor(60,8); tft.print("SERVER STATUS");
    tft.drawRect(10, 45, 300, 60, ST77XX_GREEN); tft.fillRect(10, 45, 300, 20, ST77XX_GREEN);
    tft.setTextColor(ST77XX_BLACK); tft.setTextSize(1); tft.setCursor(15, 50); tft.print("UPTIME (TIME ONLINE)");
    tft.drawRect(10, 115, 300, 60, ST77XX_YELLOW); tft.fillRect(10, 115, 300, 20, ST77XX_YELLOW);
    tft.setTextColor(ST77XX_BLACK); tft.setTextSize(1); tft.setCursor(15, 120); tft.print("CPU LOAD AVG (1 MIN)");
    tft.drawRect(10, 185, 300, 60, ST77XX_CYAN); tft.fillRect(10, 185, 300, 20, ST77XX_CYAN);
    tft.setTextColor(ST77XX_BLACK); tft.setTextSize(1); tft.setCursor(15, 190); tft.print("ROOT HD SPACE");
    tft.setTextSize(1); tft.setTextColor(ST77XX_WHITE); tft.setCursor(70, 280); tft.print("<< Presione BACK para salir >>");
  }
  // Parche anti-parpadeo
  tft.fillRect(15, 75, 290, 25, ST77XX_BLACK); tft.setTextColor(ST77XX_WHITE); tft.setTextSize(2); tft.setCursor(15, 75); tft.print(sysUptime);
  tft.fillRect(15, 145, 290, 25, ST77XX_BLACK); tft.setTextColor(ST77XX_WHITE); tft.setTextSize(2); tft.setCursor(15, 145); tft.print(sysLoad);
  tft.fillRect(15, 215, 290, 25, ST77XX_BLACK); tft.setTextColor(ST77XX_WHITE); tft.setTextSize(2); tft.setCursor(15, 215); tft.print(sysDisk);
}

void mostrarMensajeFeedback(String m) { limpiarPantalla(); tft.setCursor(20, 140); tft.setTextColor(ST77XX_GREEN); tft.setTextSize(3); tft.print(m); }
