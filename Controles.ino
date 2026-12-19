extern uint32_t COLOR_VERDE, COLOR_AZUL, COLOR_AMARILLO, COLOR_MORADO;
extern void encenderAro(uint32_t color);
extern AsyncMqttPublisher client;
extern String menuServicios[], menuVMs[], menuAcciones[], menuAccionesVM[], menuConfirm[];
extern void resetSharedDetails();
extern String commandStatusText;

enum EstadoConsola {
  ESTADO_DASHBOARD,
  ESTADO_MENU_MAIN,
  ESTADO_MENU_SERVICES,
  ESTADO_MENU_VMS,
  ESTADO_MENU_ACCIONES,
  ESTADO_CONFIRMACION,
  ESTADO_DETALLES,
  ESTADO_SYSTEM_VIEW,
  ESTADO_FEEDBACK
};

EstadoConsola estadoActual = ESTADO_DASHBOARD;
int posMenu = 0, limitesMenu = 2, servicioElegido = 0, accionElegida = 0, vmElegida = 0;
bool esMenuVM = false;
int estadoAnteriorCLK = HIGH;
int estadoAnteriorSW = HIGH, estadoAnteriorBACK = HIGH;
int swRawAnterior = HIGH, touchRawAnterior = LOW;
int swEstable = HIGH, touchEstable = LOW;
uint32_t swCambioRawMs = 0, touchCambioRawMs = 0;
unsigned long ultimoToque = 0;
const unsigned long TIEMPO_INACTIVIDAD = 30000;
unsigned long ultimoGiro = 0;
uint32_t feedbackInicioMs = 0;
constexpr uint32_t BUTTON_DEBOUNCE_MS = 30;
constexpr uint32_t ROTARY_DEBOUNCE_MS = 3;
constexpr uint32_t FEEDBACK_DURACION_MS = 2200;
constexpr size_t COMMAND_BUFFER_SIZE = 96;

namespace {
const char* const DOCKER_TARGETS[] = {
  "jellyfin", "metube", "portainer", "homeassistant", "qbittorrent",
  "prowlarr", "sonarr", "radarr", "bazarr"
};
const char* const DOCKER_ACTIONS[] = {"start", "stop", "restart"};
const char* const VM_ACTIONS[] = {"stop", "restart"};

const char* dockerTargetAt(int index) {
  return index >= 0 && index < 9 ? DOCKER_TARGETS[index] : nullptr;
}

bool stablePress(int raw, int& previousRaw, int& stable, uint32_t& changedAt, uint32_t now) {
  if (raw != previousRaw) {
    previousRaw = raw;
    changedAt = now;
  }
  if (raw != stable && static_cast<uint32_t>(now - changedAt) >= BUTTON_DEBOUNCE_MS) {
    stable = raw;
    return stable == LOW;
  }
  return false;
}

bool stableTouch(int raw, int& previousRaw, int& stable, uint32_t& changedAt, uint32_t now) {
  if (raw != previousRaw) {
    previousRaw = raw;
    changedAt = now;
  }
  if (raw != stable && static_cast<uint32_t>(now - changedAt) >= BUTTON_DEBOUNCE_MS) {
    stable = raw;
    return stable == HIGH;
  }
  return false;
}

bool publishCommand(const char* topic, const char* action, const char* target, bool showFeedback = true) {
  if (topic == nullptr || action == nullptr || target == nullptr) {
    commandStatusText = "Command not published: invalid selection";
    if (showFeedback) mostrarMensajeFeedback(commandStatusText);
    return false;
  }
  char payload[COMMAND_BUFFER_SIZE];
  const int length = snprintf(payload, sizeof(payload), "%s|%s", action, target);
  if (length <= 0 || static_cast<size_t>(length) >= sizeof(payload)) {
    commandStatusText = "Command not published";
    if (showFeedback) mostrarMensajeFeedback(commandStatusText);
    return false;
  }

  const bool queuedLocally = client.publish(topic, payload);
  if (queuedLocally) {
    commandStatusText = "Prepared; queued locally; execution unknown";
  } else {
    commandStatusText = "Prepared; not published: MQTT publish failed";
  }
  if (showFeedback) {
    mostrarMensajeFeedback(commandStatusText);
    estadoActual = ESTADO_FEEDBACK;
    feedbackInicioMs = millis();
  }
  return queuedLocally;
}

void requestDetails(bool vm) {
  resetSharedDetails();
  limpiarPantalla();
  estadoActual = ESTADO_DETALLES;
  if (vm) {
    publishCommand("soc/comandos/vm", "details", "alex-ubuntuserver", false);
  } else {
    publishCommand("soc/comandos/docker", "inspect", dockerTargetAt(servicioElegido), false);
  }
  actualizarVistaActual();
}

void confirmOrExecuteAction() {
  if (esMenuVM) {
    if (posMenu == 2) {
      requestDetails(true);
      return;
    }
    accionElegida = posMenu;
    estadoActual = ESTADO_CONFIRMACION;
    posMenu = 0;
    return;
  }

  if (posMenu == 3) {
    requestDetails(false);
    return;
  }
  accionElegida = posMenu;
  if (accionElegida == 1 || accionElegida == 2) {
    estadoActual = ESTADO_CONFIRMACION;
    posMenu = 0;
    return;
  }
  publishCommand("soc/comandos/docker", DOCKER_ACTIONS[accionElegida],
                 dockerTargetAt(servicioElegido));
}

void executeConfirmedAction() {
  if (esMenuVM) {
    publishCommand("soc/comandos/vm", VM_ACTIONS[accionElegida], "alex-ubuntuserver");
  } else {
    publishCommand("soc/comandos/docker", DOCKER_ACTIONS[accionElegida],
                   dockerTargetAt(servicioElegido));
  }
}

void returnToDashboard() {
  limpiarPantalla();
  estadoActual = ESTADO_DASHBOARD;
  posMenu = 0;
  dibujarDashboard();
  encenderAro(COLOR_VERDE);
}
}  // namespace

void iniciarControles() {
  pinMode(PIN_CLK, INPUT_PULLUP);
  pinMode(PIN_DT, INPUT_PULLUP);
  pinMode(PIN_SW, INPUT_PULLUP);
  pinMode(PIN_BOTON_BACK, INPUT);
  estadoAnteriorCLK = digitalRead(PIN_CLK);
  swRawAnterior = swEstable = estadoAnteriorSW = digitalRead(PIN_SW);
  touchRawAnterior = touchEstable = estadoAnteriorBACK = digitalRead(PIN_BOTON_BACK);
  const uint32_t now = millis();
  swCambioRawMs = touchCambioRawMs = now;
}

void actualizarVistaActual() {
  switch (estadoActual) {
    case ESTADO_MENU_MAIN:
      limitesMenu = 2; dibujarMenuPrincipal(posMenu); encenderAro(COLOR_AZUL); break;
    case ESTADO_MENU_SERVICES:
      limitesMenu = 8; dibujarMenuServicios(posMenu); encenderAro(COLOR_AZUL); break;
    case ESTADO_MENU_VMS:
      limitesMenu = 0; dibujarMenuVMs(posMenu); encenderAro(COLOR_AZUL); break;
    case ESTADO_MENU_ACCIONES:
      limitesMenu = esMenuVM ? 2 : 3;
      dibujarMenuAcciones(posMenu, esMenuVM ? vmElegida : servicioElegido, esMenuVM);
      encenderAro(COLOR_AZUL); break;
    case ESTADO_CONFIRMACION:
      limitesMenu = 1;
      dibujarMenuConfirmacion(posMenu, accionElegida, esMenuVM ? vmElegida : servicioElegido, esMenuVM);
      encenderAro(COLOR_AMARILLO); break;
    case ESTADO_DETALLES:
      if (esMenuVM) dibujarVistaDetalles("Ubuntu VM - received details");
      else dibujarVistaDetalles((String("Received details - ") + menuServicios[servicioElegido]).c_str());
      encenderAro(COLOR_MORADO); break;
    case ESTADO_SYSTEM_VIEW: dibujarVistaSystem(); break;
    default: break;
  }
}

void leerEncoder() {
  const uint32_t now = millis();
  const int clk = digitalRead(PIN_CLK);
  const int sw = digitalRead(PIN_SW);
  const int touchSignal = digitalRead(PIN_BOTON_BACK);

  if (estadoActual == ESTADO_FEEDBACK) {
    estadoAnteriorCLK = clk;
    (void)stablePress(sw, swRawAnterior, swEstable, swCambioRawMs, now);
    (void)stableTouch(touchSignal, touchRawAnterior, touchEstable, touchCambioRawMs, now);
    if (static_cast<uint32_t>(now - feedbackInicioMs) >= FEEDBACK_DURACION_MS) returnToDashboard();
    return;
  }

  bool huboInteraccion = false;
  if (clk != estadoAnteriorCLK && clk == HIGH && static_cast<uint32_t>(now - ultimoGiro) >= ROTARY_DEBOUNCE_MS) {
    huboInteraccion = true;
    if (estadoActual == ESTADO_DASHBOARD) {
      estadoActual = ESTADO_MENU_MAIN;
      posMenu = 0;
      limpiarPantalla();
    } else {
      posMenu += digitalRead(PIN_DT) != clk ? 1 : -1;
      if (posMenu < 0) posMenu = limitesMenu;
      if (posMenu > limitesMenu) posMenu = 0;
    }
    actualizarVistaActual();
    ultimoGiro = now;
  }
  estadoAnteriorCLK = clk;

  const bool selectPressed = stablePress(sw, swRawAnterior, swEstable, swCambioRawMs, now);
  const bool backPressed = stableTouch(touchSignal, touchRawAnterior, touchEstable, touchCambioRawMs, now);
  if (selectPressed) {
    huboInteraccion = true;
    limpiarPantalla();
    switch (estadoActual) {
      case ESTADO_DASHBOARD:
        estadoActual = ESTADO_MENU_MAIN; posMenu = 0; break;
      case ESTADO_MENU_MAIN:
        if (posMenu == 0) { estadoActual = ESTADO_MENU_SERVICES; posMenu = 0; esMenuVM = false; }
        else if (posMenu == 1) { estadoActual = ESTADO_MENU_VMS; posMenu = 0; esMenuVM = true; }
        else {
          estadoActual = ESTADO_SYSTEM_VIEW;
          (void)publishCommand("soc/comandos/docker", "stats", "system", false);
        }
        break;
      case ESTADO_MENU_SERVICES:
        if (posMenu >= 0 && posMenu < 9) {
          servicioElegido = posMenu; esMenuVM = false;
          estadoActual = ESTADO_MENU_ACCIONES; posMenu = 0;
        }
        break;
      case ESTADO_MENU_VMS:
        if (posMenu == 0) { vmElegida = 0; esMenuVM = true; estadoActual = ESTADO_MENU_ACCIONES; posMenu = 0; }
        break;
      case ESTADO_MENU_ACCIONES: confirmOrExecuteAction(); break;
      case ESTADO_CONFIRMACION:
        if (posMenu == 0) executeConfirmedAction();
      else { estadoActual = ESTADO_MENU_ACCIONES; posMenu = accionElegida; }
        break;
      default: break;
    }
    actualizarVistaActual();
  }

  if (backPressed) {
    huboInteraccion = true;
    if (estadoActual == ESTADO_DASHBOARD) {
      // Dashboard is the root screen.
    } else if (estadoActual == ESTADO_MENU_MAIN) {
      returnToDashboard();
    } else if (estadoActual == ESTADO_MENU_SERVICES || estadoActual == ESTADO_MENU_VMS) {
      const int previousSection = estadoActual == ESTADO_MENU_VMS ? 1 : 0;
      estadoActual = ESTADO_MENU_MAIN;
      posMenu = previousSection;
      limpiarPantalla(); actualizarVistaActual();
    } else if (estadoActual == ESTADO_MENU_ACCIONES) {
      estadoActual = esMenuVM ? ESTADO_MENU_VMS : ESTADO_MENU_SERVICES;
      posMenu = esMenuVM ? vmElegida : servicioElegido;
      limpiarPantalla(); actualizarVistaActual();
    } else if (estadoActual == ESTADO_CONFIRMACION) {
      estadoActual = ESTADO_MENU_ACCIONES; posMenu = accionElegida;
      limpiarPantalla(); actualizarVistaActual();
    } else if (estadoActual == ESTADO_DETALLES || estadoActual == ESTADO_SYSTEM_VIEW) {
      estadoActual = estadoActual == ESTADO_DETALLES
          ? ESTADO_MENU_ACCIONES : ESTADO_MENU_MAIN;
      posMenu = estadoActual == ESTADO_MENU_ACCIONES ? (esMenuVM ? 2 : 3) : 2;
      limpiarPantalla(); actualizarVistaActual();
    } else {
      returnToDashboard();
    }
  }

  if (huboInteraccion) ultimoToque = now;
  if (static_cast<uint32_t>(now - ultimoToque) > TIEMPO_INACTIVIDAD && estadoActual != ESTADO_DASHBOARD) {
    returnToDashboard();
  }
}

bool estamosEnDashboard() { return estadoActual == ESTADO_DASHBOARD; }
bool estamosEnServicios() { return estadoActual == ESTADO_MENU_SERVICES; }
bool estamosEnDetalles() { return estadoActual == ESTADO_DETALLES; }
bool estamosEnSystem() { return estadoActual == ESTADO_SYSTEM_VIEW; }
