#include <espMqttClientAsync.h>

extern bool backendAvailabilityKnown;
extern bool backendAvailable;

namespace {
constexpr UBaseType_t STATE_EVENT_QUEUE_DEPTH = 16;
constexpr UBaseType_t TELEMETRY_QUEUE_DEPTH = 24;
constexpr UBaseType_t MAX_STATE_EVENTS_PER_LOOP = STATE_EVENT_QUEUE_DEPTH;
constexpr UBaseType_t MAX_TELEMETRY_EVENTS_PER_LOOP = 2;
constexpr size_t MAX_TOPIC_BYTES = 127;
constexpr size_t MAX_PAYLOAD_BYTES = 256;
constexpr uint32_t WIFI_RETRY_INTERVAL_MS = 10000;
constexpr uint32_t WIFI_ATTEMPT_TIMEOUT_MS = 20000;
constexpr uint32_t WIFI_CANCEL_CHECK_INTERVAL_MS = 2000;
constexpr uint32_t MQTT_RETRY_INTERVAL_MS = 5000;
constexpr uint32_t MQTT_ATTEMPT_TIMEOUT_MS = 15000;
constexpr uint32_t DROP_REPORT_INTERVAL_MS = 5000;

constexpr uint8_t WIFI_CONNECTED_BIT = 1U << 0;
constexpr uint8_t MQTT_CONNECTED_BIT = 1U << 1;
constexpr uint8_t MQTT_BUSY_BIT = 1U << 2;
constexpr uint8_t MQTT_CANCEL_REQUESTED_BIT = 1U << 3;
constexpr uint8_t MQTT_CANCEL_ATTEMPTED_BIT = 1U << 4;

enum class StateEventType : uint8_t {
  WifiGotIp,
  WifiDisconnected,
  MqttConnected,
  MqttDisconnected,
  MqttSubscribed
};

struct StateEvent {
  StateEventType type;
  uint8_t detail;
};

struct TelemetryEvent {
  uint32_t sessionGeneration;
  uint16_t payloadLength;
  char topic[MAX_TOPIC_BYTES + 1];
  uint8_t payload[MAX_PAYLOAD_BYTES + 1];
};

struct ConnectionSnapshot {
  uint8_t bits;
  uint32_t mqttGeneration;
};

QueueHandle_t stateEventQueue = nullptr;
QueueHandle_t telemetryEventQueue = nullptr;
espMqttClientAsync mqttClient;
portMUX_TYPE connectionStateMux = portMUX_INITIALIZER_UNLOCKED;
uint8_t connectionStateBits = 0;
uint32_t mqttSessionGeneration = 0;

// These retry timers are owned only by the Arduino loop.
bool wifiAttemptActive = false;
bool wifiCancellationPending = false;
uint32_t lastWifiAttemptMs = 0;
uint32_t wifiAttemptStartedMs = 0;
uint32_t wifiCancelStartedMs = 0;
uint32_t lastMqttAttemptMs = 0;
uint32_t mqttAttemptStartedMs = 0;
bool mqttAttemptWatchdogActive = false;
uint32_t handledMqttSessionGeneration = 0;
uint32_t backendAvailabilitySessionGeneration = 0;
uint32_t lastDropReportMs = 0;
uint32_t reportedStateDrops = 0;
uint32_t reportedTelemetryDrops = 0;
std::atomic<uint32_t> droppedStateEvents{0};
std::atomic<uint32_t> droppedTelemetryEvents{0};
bool communicationsReady = false;
bool queueInitializationAttempted = false;

// The fragment assembler is callback-owned; completed messages are copied to the loop queue.
char assemblingTopic[MAX_TOPIC_BYTES + 1];
uint8_t assemblingPayload[MAX_PAYLOAD_BYTES];
uint32_t assemblingSessionGeneration = 0;
size_t assemblingTotal = 0;
size_t assemblingReceived = 0;
bool assemblingMessage = false;

bool elapsed(uint32_t now, uint32_t since, uint32_t interval) {
  return static_cast<uint32_t>(now - since) >= interval;
}

ConnectionSnapshot readConnectionSnapshot() {
  ConnectionSnapshot snapshot{};
  portENTER_CRITICAL(&connectionStateMux);
  snapshot.bits = connectionStateBits;
  snapshot.mqttGeneration = mqttSessionGeneration;
  portEXIT_CRITICAL(&connectionStateMux);
  return snapshot;
}

void updateWiFiConnectionState(bool connected) {
  portENTER_CRITICAL(&connectionStateMux);
  if (connected) {
    connectionStateBits |= WIFI_CONNECTED_BIT;
  } else {
    connectionStateBits &= static_cast<uint8_t>(~(WIFI_CONNECTED_BIT | MQTT_CONNECTED_BIT));
    if ((connectionStateBits & MQTT_BUSY_BIT) != 0) {
      connectionStateBits |= MQTT_CANCEL_REQUESTED_BIT;
    }
  }
  portEXIT_CRITICAL(&connectionStateMux);
}

bool beginMqttAttemptState() {
  bool accepted = false;
  portENTER_CRITICAL(&connectionStateMux);
  if ((connectionStateBits & WIFI_CONNECTED_BIT) != 0 &&
      (connectionStateBits & (MQTT_CONNECTED_BIT | MQTT_BUSY_BIT)) == 0) {
    connectionStateBits |= MQTT_BUSY_BIT;
    connectionStateBits &= static_cast<uint8_t>(~(MQTT_CANCEL_REQUESTED_BIT | MQTT_CANCEL_ATTEMPTED_BIT));
    accepted = true;
  }
  portEXIT_CRITICAL(&connectionStateMux);
  return accepted;
}

void rejectMqttAttemptState() {
  portENTER_CRITICAL(&connectionStateMux);
  connectionStateBits &= static_cast<uint8_t>(~(MQTT_BUSY_BIT | MQTT_CANCEL_REQUESTED_BIT | MQTT_CANCEL_ATTEMPTED_BIT));
  portEXIT_CRITICAL(&connectionStateMux);
}

bool markMqttConnectedIfCurrent(bool wifiStatusConnected) {
  bool accepted = false;
  portENTER_CRITICAL(&connectionStateMux);
  if (wifiStatusConnected &&
      (connectionStateBits & (WIFI_CONNECTED_BIT | MQTT_BUSY_BIT)) == (WIFI_CONNECTED_BIT | MQTT_BUSY_BIT) &&
      (connectionStateBits & MQTT_CANCEL_REQUESTED_BIT) == 0) {
    if ((connectionStateBits & MQTT_CONNECTED_BIT) == 0) {
      connectionStateBits |= MQTT_CONNECTED_BIT;
      ++mqttSessionGeneration;
    }
    accepted = true;
  } else {
    connectionStateBits &= static_cast<uint8_t>(~MQTT_CONNECTED_BIT);
  }
  portEXIT_CRITICAL(&connectionStateMux);
  return accepted;
}

void markMqttDisconnected() {
  // In espMqttClient 1.7.3 this callback follows transition to State::disconnected,
  // after the AsyncTCP transport reports disconnected. Until then the client stays quarantined.
  portENTER_CRITICAL(&connectionStateMux);
  connectionStateBits &= static_cast<uint8_t>(~(MQTT_CONNECTED_BIT | MQTT_BUSY_BIT |
                                                  MQTT_CANCEL_REQUESTED_BIT | MQTT_CANCEL_ATTEMPTED_BIT));
  portEXIT_CRITICAL(&connectionStateMux);
}

bool claimMqttCancellationRequest() {
  bool shouldRequest = false;
  portENTER_CRITICAL(&connectionStateMux);
  if ((connectionStateBits & MQTT_BUSY_BIT) != 0 &&
      (connectionStateBits & MQTT_CANCEL_REQUESTED_BIT) != 0 &&
      (connectionStateBits & MQTT_CANCEL_ATTEMPTED_BIT) == 0) {
    connectionStateBits |= MQTT_CANCEL_ATTEMPTED_BIT;
    shouldRequest = true;
  }
  portEXIT_CRITICAL(&connectionStateMux);
  return shouldRequest;
}

bool queueStateEvent(const StateEvent& event) {
  // Best-effort notifications drop newest on overflow; connection bits remain authoritative.
  if (stateEventQueue == nullptr || xQueueSend(stateEventQueue, &event, 0) != pdPASS) {
    droppedStateEvents.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  return true;
}

bool queueTelemetryEvent(const TelemetryEvent& event) {
  if (telemetryEventQueue == nullptr) {
    droppedTelemetryEvents.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  if (xQueueSend(telemetryEventQueue, &event, 0) == pdPASS) {
    return true;
  }

  // Telemetry is best-effort: evict the oldest item and retain the newest sample.
  TelemetryEvent discarded{};
  if (xQueueReceive(telemetryEventQueue, &discarded, 0) == pdPASS) {
    droppedTelemetryEvents.fetch_add(1, std::memory_order_relaxed);
    if (xQueueSend(telemetryEventQueue, &event, 0) == pdPASS) {
      return true;
    }
  }
  // The loop may have freed a slot between the first send and eviction attempt.
  if (xQueueSend(telemetryEventQueue, &event, 0) == pdPASS) {
    return true;
  }
  droppedTelemetryEvents.fetch_add(1, std::memory_order_relaxed);
  return false;
}

void startWiFiAttempt(uint32_t now) {
  wifiAttemptActive = true;
  wifiAttemptStartedMs = now;
  lastWifiAttemptMs = now;
  Serial.println("Starting asynchronous Wi-Fi attempt.");
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}

void startMqttAttempt(uint32_t now) {
  lastMqttAttemptMs = now;
  if (!beginMqttAttemptState()) {
    return;
  }
  mqttAttemptStartedMs = now;
  mqttAttemptWatchdogActive = true;
  if (WiFi.status() != WL_CONNECTED) {
    rejectMqttAttemptState();
    return;
  }
  Serial.println("Starting asynchronous MQTT attempt.");
  if (!mqttClient.connect()) {
    rejectMqttAttemptState();
    Serial.println("MQTT connect initiation failed; retry will be timed.");
  } else {
    Serial.println("MQTT connect initiated; waiting for callback.");
  }
}

void onWiFiEvent(WiFiEvent_t event, WiFiEventInfo_t info) {
  (void)info;
  StateEvent stateEvent{};
  if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
    updateWiFiConnectionState(true);
    stateEvent.type = StateEventType::WifiGotIp;
    queueStateEvent(stateEvent);
  } else if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    updateWiFiConnectionState(false);
    stateEvent.type = StateEventType::WifiDisconnected;
    queueStateEvent(stateEvent);
  }
}

void onMqttConnect(bool sessionPresent) {
  const bool accepted = markMqttConnectedIfCurrent(WiFi.status() == WL_CONNECTED);
  StateEvent stateEvent{};
  stateEvent.type = StateEventType::MqttConnected;
  stateEvent.detail = static_cast<uint8_t>((sessionPresent ? 1U : 0U) | (accepted ? 0x80U : 0U));
  queueStateEvent(stateEvent);
}

void onMqttDisconnect(espMqttClientTypes::DisconnectReason reason) {
  markMqttDisconnected();
  StateEvent stateEvent{};
  stateEvent.type = StateEventType::MqttDisconnected;
  stateEvent.detail = static_cast<uint8_t>(reason);
  queueStateEvent(stateEvent);
}

void onMqttSubscribe(uint16_t packetId,
                     const espMqttClientTypes::SubscribeReturncode* codes,
                     size_t length) {
  (void)packetId;
  StateEvent stateEvent{};
  stateEvent.type = StateEventType::MqttSubscribed;
  stateEvent.detail = (codes != nullptr && length > 0) ? static_cast<uint8_t>(codes[0]) : 0xFF;
  queueStateEvent(stateEvent);
}

void onMqttMessage(const espMqttClientTypes::MessageProperties& properties,
                   const char* topic,
                   const uint8_t* payload,
                   size_t len,
                   size_t index,
                   size_t total) {
  (void)properties;
  if (topic == nullptr || total > MAX_PAYLOAD_BYTES || len > total ||
      index > total || len > total - index) {
    assemblingMessage = false;
    droppedTelemetryEvents.fetch_add(1, std::memory_order_relaxed);
    return;
  }

  const ConnectionSnapshot callbackState = readConnectionSnapshot();
  const uint8_t requiredBits = WIFI_CONNECTED_BIT | MQTT_CONNECTED_BIT;
  if ((callbackState.bits & requiredBits) != requiredBits ||
      (callbackState.bits & MQTT_CANCEL_REQUESTED_BIT) != 0 ||
      WiFi.status() != WL_CONNECTED) {
    assemblingMessage = false;
    droppedTelemetryEvents.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  if (index == 0) {
    const size_t topicLength = strnlen(topic, MAX_TOPIC_BYTES + 1);
    if (topicLength > MAX_TOPIC_BYTES) {
      assemblingMessage = false;
      droppedTelemetryEvents.fetch_add(1, std::memory_order_relaxed);
      return;
    }
    memcpy(assemblingTopic, topic, topicLength);
    assemblingTopic[topicLength] = '\0';
    assemblingSessionGeneration = callbackState.mqttGeneration;
    assemblingTotal = total;
    assemblingReceived = 0;
    assemblingMessage = true;
  }

  if (!assemblingMessage || callbackState.mqttGeneration != assemblingSessionGeneration ||
      index != assemblingReceived || total != assemblingTotal ||
      strcmp(topic, assemblingTopic) != 0) {
    assemblingMessage = false;
    droppedTelemetryEvents.fetch_add(1, std::memory_order_relaxed);
    return;
  }

  if (len > 0) {
    if (payload == nullptr) {
      assemblingMessage = false;
      droppedTelemetryEvents.fetch_add(1, std::memory_order_relaxed);
      return;
    }
    memcpy(assemblingPayload + index, payload, len);
  }
  assemblingReceived += len;

  if (assemblingReceived == assemblingTotal) {
    TelemetryEvent event{};
    event.sessionGeneration = assemblingSessionGeneration;
    event.payloadLength = static_cast<uint16_t>(assemblingTotal);
    const size_t topicLength = strlen(assemblingTopic);
    memcpy(event.topic, assemblingTopic, topicLength + 1);
    if (assemblingTotal > 0) {
      memcpy(event.payload, assemblingPayload, assemblingTotal);
    }
    event.payload[assemblingTotal] = '\0';
    queueTelemetryEvent(event);
    assemblingMessage = false;
  }
}

void handleStateEvent(const StateEvent& event) {
  switch (event.type) {
    case StateEventType::WifiGotIp:
      wifiAttemptActive = false;
      wifiCancellationPending = false;
      Serial.print("Wi-Fi connected; IP: ");
      Serial.println(WiFi.localIP());
      break;
    case StateEventType::WifiDisconnected:
      lastWifiAttemptMs = millis();
      Serial.println("Wi-Fi disconnected; MQTT state invalidated.");
      break;
    case StateEventType::MqttConnected:
      if ((event.detail & 0x80U) != 0) {
        Serial.printf("MQTT connected; sessionPresent=%u.\n", event.detail & 0x01U);
      } else {
        Serial.println("MQTT connect callback ignored because Wi-Fi or the attempt is no longer current.");
      }
      break;
    case StateEventType::MqttDisconnected:
      Serial.printf("MQTT disconnected; reason=%u. Retry is scheduled.\n", event.detail);
      break;
    case StateEventType::MqttSubscribed:
      if (event.detail == 0xFF) {
        Serial.println("SUBACK was empty or unavailable.");
      } else if (event.detail == 0x80) {
        Serial.println("Broker rejected the telemetry subscription.");
      } else if (event.detail <= 2) {
        Serial.printf("Telemetry subscription granted at QoS %u.\n", event.detail);
      } else {
        Serial.printf("SUBACK returned unknown code 0x%02X.\n", event.detail);
      }
      break;
  }
}
}  // namespace

bool AsyncMqttPublisher::publish(const char* topic, const char* payload) {
  if (topic == nullptr || payload == nullptr) {
    return false;
  }
  const ConnectionSnapshot state = readConnectionSnapshot();
  if ((state.bits & (WIFI_CONNECTED_BIT | MQTT_CONNECTED_BIT)) !=
          (WIFI_CONNECTED_BIT | MQTT_CONNECTED_BIT) ||
      (state.bits & MQTT_CANCEL_REQUESTED_BIT) != 0 || WiFi.status() != WL_CONNECTED) {
    return false;
  }
  // A nonzero packet id means locally queued only; it is not backend execution confirmation.
  return mqttClient.publish(topic, 0, false, payload) != 0;
}

void iniciarComunicaciones() {
  if (queueInitializationAttempted) {
    return;
  }
  queueInitializationAttempted = true;
  stateEventQueue = xQueueCreate(STATE_EVENT_QUEUE_DEPTH, sizeof(StateEvent));
  telemetryEventQueue = xQueueCreate(TELEMETRY_QUEUE_DEPTH, sizeof(TelemetryEvent));
  if (stateEventQueue == nullptr || telemetryEventQueue == nullptr) {
    Serial.println("Network event queues could not be allocated; communications disabled.");
    if (stateEventQueue != nullptr) {
      vQueueDelete(stateEventQueue);
      stateEventQueue = nullptr;
    }
    if (telemetryEventQueue != nullptr) {
      vQueueDelete(telemetryEventQueue);
      telemetryEventQueue = nullptr;
    }
    return;
  }

  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_STA);
  WiFi.onEvent(onWiFiEvent);

  mqttClient.onConnect(onMqttConnect);
  mqttClient.onDisconnect(onMqttDisconnect);
  mqttClient.onSubscribe(onMqttSubscribe);
  mqttClient.onMessage(onMqttMessage);
  mqttClient.setServer(MQTT_SERVER, MQTT_PORT);
  communicationsReady = true;

  if (WIFI_SSID[0] == '\0' || WIFI_PASSWORD[0] == '\0') {
    Serial.println("Wi-Fi credentials are not configured; local controls remain available.");
    return;
  }
  startWiFiAttempt(millis());
}

void actualizarComunicaciones() {
  if (!communicationsReady) {
    return;
  }
  const uint32_t now = millis();

  StateEvent stateEvent{};
  for (UBaseType_t i = 0; i < MAX_STATE_EVENTS_PER_LOOP; ++i) {
    if (xQueueReceive(stateEventQueue, &stateEvent, 0) != pdPASS) {
      break;
    }
    handleStateEvent(stateEvent);
  }

  ConnectionSnapshot activeSession = readConnectionSnapshot();
  const uint8_t requiredConnectionBits = WIFI_CONNECTED_BIT | MQTT_CONNECTED_BIT;
  const bool mqttSessionActive =
      (activeSession.bits & requiredConnectionBits) == requiredConnectionBits &&
      (activeSession.bits & MQTT_CANCEL_REQUESTED_BIT) == 0 && WiFi.status() == WL_CONNECTED;
  if (!mqttSessionActive) {
    backendAvailable = false;
    backendAvailabilityKnown = false;
    invalidarTelemetriaSesion();
  } else if (activeSession.mqttGeneration != backendAvailabilitySessionGeneration) {
    backendAvailabilitySessionGeneration = activeSession.mqttGeneration;
    backendAvailable = false;
    backendAvailabilityKnown = false;
    invalidarTelemetriaSesion();
  }
  actualizarCaducidadTelemetria(now);

  for (UBaseType_t i = 0; i < MAX_TELEMETRY_EVENTS_PER_LOOP; ++i) {
    TelemetryEvent telemetryEvent{};
    if (xQueueReceive(telemetryEventQueue, &telemetryEvent, 0) != pdPASS) {
      break;
    }
    const ConnectionSnapshot currentSession = readConnectionSnapshot();
    const bool eventSessionIsCurrent =
        telemetryEvent.sessionGeneration == currentSession.mqttGeneration &&
        (currentSession.bits & requiredConnectionBits) == requiredConnectionBits &&
        (currentSession.bits & MQTT_CANCEL_REQUESTED_BIT) == 0 && WiFi.status() == WL_CONNECTED;
    if (!eventSessionIsCurrent) {
      droppedTelemetryEvents.fetch_add(1, std::memory_order_relaxed);
      continue;
    }
    if (telemetryEvent.sessionGeneration != backendAvailabilitySessionGeneration) {
      backendAvailabilitySessionGeneration = telemetryEvent.sessionGeneration;
      backendAvailable = false;
      backendAvailabilityKnown = false;
    }
    procesarMensajeMqtt(telemetryEvent.topic, telemetryEvent.payload, telemetryEvent.payloadLength);
  }
  ConnectionSnapshot state = readConnectionSnapshot();
  const bool wifiStatusConnected = WiFi.status() == WL_CONNECTED;
  if ((state.bits & WIFI_CONNECTED_BIT) != 0 && !wifiStatusConnected) {
    updateWiFiConnectionState(false);
    state = readConnectionSnapshot();
  }
  const bool wifiConnected = (state.bits & WIFI_CONNECTED_BIT) != 0 && wifiStatusConnected;
  if (wifiConnected) {
    wifiAttemptActive = false;
    wifiCancellationPending = false;
  } else {
    if (wifiAttemptActive && elapsed(now, wifiAttemptStartedMs, WIFI_ATTEMPT_TIMEOUT_MS)) {
      wifiAttemptActive = false;
      wifiCancellationPending = true;
      wifiCancelStartedMs = now;
      lastWifiAttemptMs = now;
      if (WiFi.disconnectAsync(false, false)) {
        Serial.println("Wi-Fi attempt timed out; asynchronous cancellation requested.");
      } else {
        Serial.println("Wi-Fi cancellation was not accepted; retry remains gated.");
      }
    }

    if (wifiCancellationPending && elapsed(now, wifiCancelStartedMs, WIFI_CANCEL_CHECK_INTERVAL_MS)) {
      const wl_status_t status = WiFi.status();
      if (status == WL_DISCONNECTED || status == WL_CONNECT_FAILED || status == WL_NO_SSID_AVAIL) {
        wifiCancellationPending = false;
        lastWifiAttemptMs = now;
        Serial.println("Wi-Fi attempt cancellation confirmed; retry is scheduled.");
      } else {
        WiFi.disconnectAsync(false, false);
        wifiCancelStartedMs = now;
      }
    }

    if (WIFI_SSID[0] != '\0' && WIFI_PASSWORD[0] != '\0' &&
        !wifiAttemptActive && !wifiCancellationPending &&
        elapsed(now, lastWifiAttemptMs, WIFI_RETRY_INTERVAL_MS)) {
      startWiFiAttempt(now);
    }
  }

  state = readConnectionSnapshot();
  if ((state.bits & MQTT_CONNECTED_BIT) != 0) {
    mqttAttemptWatchdogActive = false;
  } else if ((state.bits & MQTT_BUSY_BIT) != 0 && mqttAttemptWatchdogActive &&
             elapsed(now, mqttAttemptStartedMs, MQTT_ATTEMPT_TIMEOUT_MS)) {
    portENTER_CRITICAL(&connectionStateMux);
    connectionStateBits |= MQTT_CANCEL_REQUESTED_BIT;
    portEXIT_CRITICAL(&connectionStateMux);
    mqttAttemptWatchdogActive = false;
    lastMqttAttemptMs = now;
    Serial.println("MQTT attempt timed out; client is quarantined until disconnect callback.");
  } else if ((state.bits & MQTT_BUSY_BIT) == 0) {
    mqttAttemptWatchdogActive = false;
  }

  state = readConnectionSnapshot();
  if (claimMqttCancellationRequest()) {
    if (mqttClient.disconnect(true)) {
      Serial.println("Asynchronous MQTT disconnect requested; client remains busy until callback.");
    } else {
      Serial.println("MQTT disconnect request was not accepted; client remains quarantined.");
    }
  }

  state = readConnectionSnapshot();
  const bool loopWifiConnected = (state.bits & WIFI_CONNECTED_BIT) != 0 && WiFi.status() == WL_CONNECTED;
  const bool loopMqttConnected = (state.bits & MQTT_CONNECTED_BIT) != 0 && loopWifiConnected;
  if (state.mqttGeneration != handledMqttSessionGeneration) {
    handledMqttSessionGeneration = state.mqttGeneration;
    if (loopMqttConnected && (state.bits & MQTT_CANCEL_REQUESTED_BIT) == 0) {
      const uint16_t packetId = mqttClient.subscribe("soc/telemetry/#", 0);
      if (packetId == 0) {
        Serial.println("Telemetry subscription could not be queued.");
      } else {
        Serial.printf("Telemetry subscription requested; packetId=%u.\n", packetId);
      }
    }
  }

  if (loopWifiConnected && !loopMqttConnected &&
      (state.bits & MQTT_BUSY_BIT) == 0 &&
      elapsed(now, lastMqttAttemptMs, MQTT_RETRY_INTERVAL_MS)) {
    startMqttAttempt(now);
  }

  if (elapsed(now, lastDropReportMs, DROP_REPORT_INTERVAL_MS)) {
    lastDropReportMs = now;
    const uint32_t stateDrops = droppedStateEvents.load(std::memory_order_relaxed);
    const uint32_t telemetryDrops = droppedTelemetryEvents.load(std::memory_order_relaxed);
    if (stateDrops != reportedStateDrops || telemetryDrops != reportedTelemetryDrops) {
      Serial.printf("Dropped events: state=%lu telemetry=%lu\n",
                    static_cast<unsigned long>(stateDrops),
                    static_cast<unsigned long>(telemetryDrops));
      reportedStateDrops = stateDrops;
      reportedTelemetryDrops = telemetryDrops;
    }
  }
}

void leerEstadoComunicaciones(bool& wifiConnected, bool& mqttConnected) {
  const ConnectionSnapshot snapshot = readConnectionSnapshot();
  wifiConnected = (snapshot.bits & WIFI_CONNECTED_BIT) != 0 && WiFi.status() == WL_CONNECTED;
  mqttConnected = wifiConnected && (snapshot.bits & MQTT_CONNECTED_BIT) != 0 &&
                  (snapshot.bits & MQTT_CANCEL_REQUESTED_BIT) == 0;
}
