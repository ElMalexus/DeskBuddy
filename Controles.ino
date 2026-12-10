extern uint32_t COLOR_VERDE, COLOR_AZUL, COLOR_AMARILLO, COLOR_MORADO, COLOR_ROJO;
extern void encenderAro(uint32_t color);
extern PubSubClient client;
extern String menuServicios[], menuVMs[], menuAcciones[];

enum EstadoConsola { ESTADO_DASHBOARD, ESTADO_MENU_MAIN, ESTADO_MENU_SERVICES, ESTADO_MENU_VMS, ESTADO_MENU_ACCIONES, ESTADO_CONFIRMACION, ESTADO_DETALLES, ESTADO_SYSTEM_VIEW };
EstadoConsola estadoActual = ESTADO_DASHBOARD; 

int posMenu = 0, limitesMenu = 2, servicioElegido = 0, accionElegida = 0, vmElegida = 0;
bool esMenuVM = false; 
int estadoAnteriorCLK, estadoAnteriorSW = HIGH, estadoAnteriorBACK = HIGH;
unsigned long ultimoToque = 0; const unsigned long TIEMPO_INACTIVIDAD = 30000;
unsigned long ultimoGiro = 0, ultimoClic = 0, ultimoBack = 0;

void iniciarControles() {
  pinMode(PIN_CLK, INPUT_PULLUP); pinMode(PIN_DT, INPUT_PULLUP); pinMode(PIN_SW, INPUT_PULLUP); pinMode(PIN_BOTON_BACK, INPUT_PULLUP);
  estadoAnteriorCLK = digitalRead(PIN_CLK);
}

void actualizarVistaActual() {
  if (estadoActual == ESTADO_MENU_MAIN) { limitesMenu = 2; dibujarMenuPrincipal(posMenu); encenderAro(COLOR_AZUL); }
  else if (estadoActual == ESTADO_MENU_SERVICES) { limitesMenu = 8; dibujarMenuServicios(posMenu); encenderAro(COLOR_AZUL); }
  else if (estadoActual == ESTADO_MENU_VMS) { limitesMenu = 0; dibujarMenuVMs(posMenu); encenderAro(COLOR_AZUL); }
  else if (estadoActual == ESTADO_MENU_ACCIONES) { limitesMenu = 3; dibujarMenuAcciones(posMenu, esMenuVM ? vmElegida : servicioElegido); encenderAro(COLOR_AZUL); }
  else if (estadoActual == ESTADO_CONFIRMACION) { limitesMenu = 1; dibujarMenuConfirmacion(posMenu, accionElegida, esMenuVM ? vmElegida : servicioElegido); encenderAro(COLOR_AMARILLO); }
  else if (estadoActual == ESTADO_DETALLES) { dibujarMenuDetalles(servicioElegido); encenderAro(COLOR_MORADO); }
  else if (estadoActual == ESTADO_SYSTEM_VIEW) { dibujarVistaSystem(); }
}

void leerEncoder() {
  int clk = digitalRead(PIN_CLK); int sw = digitalRead(PIN_SW); int back = digitalRead(PIN_BOTON_BACK);
  bool huboInteraccion = false;

  // --- GIRO ---
  if (clk != estadoAnteriorCLK && clk == HIGH) {
    if (millis() - ultimoGiro > 15) {
      huboInteraccion = true;
      if (estadoActual == ESTADO_DASHBOARD) { estadoActual = ESTADO_MENU_MAIN; posMenu = 0; limpiarPantalla(); }
      else { 
        if (digitalRead(PIN_DT) != clk) posMenu++; else posMenu--; 
        if (posMenu < 0) posMenu = limitesMenu; if (posMenu > limitesMenu) posMenu = 0; 
      }
      actualizarVistaActual(); ultimoGiro = millis();
    }
  }
  estadoAnteriorCLK = clk;

  // --- CLIC (BOTÓN) ---
  if (sw == LOW && estadoAnteriorSW == HIGH) {
    if (millis() - ultimoClic > 50) {
      huboInteraccion = true; 
      
      // CORRECCIÓN: Limpia la pantalla ANTES de cambiar de menú
      limpiarPantalla(); 

      if (estadoActual == ESTADO_DASHBOARD) { estadoActual = ESTADO_MENU_MAIN; posMenu = 0; }
      else if (estadoActual == ESTADO_MENU_MAIN) {
        if (posMenu == 0) { estadoActual = ESTADO_MENU_SERVICES; posMenu = 0; esMenuVM = false; }
        else if (posMenu == 1) { estadoActual = ESTADO_MENU_VMS; posMenu = 0; esMenuVM = true; }
        else if (posMenu == 2) { estadoActual = ESTADO_SYSTEM_VIEW; client.publish("soc/comandos/docker", "stats|system"); }
      }
      else if (estadoActual == ESTADO_MENU_SERVICES || estadoActual == ESTADO_MENU_VMS) {
        if (!esMenuVM) servicioElegido = posMenu; else vmElegida = posMenu;
        estadoActual = ESTADO_MENU_ACCIONES; posMenu = 0;
      }
      else if (estadoActual == ESTADO_MENU_ACCIONES) { 
        accionElegida = posMenu; 
        if (accionElegida == 3) {
           estadoActual = ESTADO_DETALLES;
           String payloadInspect = "inspect|" + menuServicios[servicioElegido];
           client.publish("soc/comandos/docker", payloadInspect.c_str());
        } else {
           estadoActual = ESTADO_CONFIRMACION; posMenu = 0; 
        }
      }
      else if (estadoActual == ESTADO_CONFIRMACION) {
        if (posMenu == 0) { 
          String cmd = menuAcciones[accionElegida]; cmd.toLowerCase();
          String target = esMenuVM ? menuVMs[vmElegida] : menuServicios[servicioElegido];
          String payload = cmd + "|" + target;
          client.publish(esMenuVM ? "soc/comandos/vm" : "soc/comandos/docker", payload.c_str());
          
          mostrarMensajeFeedback("Comando Enviado!"); delay(1500); 
          limpiarPantalla();
          estadoActual = ESTADO_DASHBOARD; dibujarDashboard(); encenderAro(COLOR_VERDE);
        } else { estadoActual = ESTADO_MENU_MAIN; posMenu = 0; }
      }
      actualizarVistaActual(); ultimoClic = millis();
    }
  }
  estadoAnteriorSW = sw;

  // --- BOTÓN ATRÁS ---
  if (back == LOW && estadoAnteriorBACK == HIGH) {
    if (millis() - ultimoBack > 50) {
      huboInteraccion = true;
      
      // CORRECCIÓN: Limpia la pantalla al regresar
      limpiarPantalla();

      if (estadoActual == ESTADO_DASHBOARD) { /* nada */ }
      else if (estadoActual == ESTADO_MENU_MAIN) { estadoActual = ESTADO_DASHBOARD; dibujarDashboard(); encenderAro(COLOR_VERDE); }
      else { estadoActual = ESTADO_MENU_MAIN; posMenu = 0; }
      actualizarVistaActual(); ultimoBack = millis();
    }
  }
  estadoAnteriorBACK = back;

  // --- TIMEOUT ---
  if (huboInteraccion) ultimoToque = millis();
  if (millis() - ultimoToque > TIEMPO_INACTIVIDAD && estadoActual != ESTADO_DASHBOARD) {
    limpiarPantalla();
    estadoActual = ESTADO_DASHBOARD; dibujarDashboard(); encenderAro(COLOR_VERDE);
  }
}

bool estamosEnDashboard() { return estadoActual == ESTADO_DASHBOARD; }
bool estamosEnServicios() { return estadoActual == ESTADO_MENU_SERVICES; }
bool estamosEnDetalles() { return estadoActual == ESTADO_DETALLES; }
bool estamosEnSystem() { return estadoActual == ESTADO_SYSTEM_VIEW; }