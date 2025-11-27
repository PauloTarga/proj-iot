#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>



const char* WIFI_SSID = "iot";
const char* WIFI_PASS = "123mudar";

const char* MQTT_BROKER = "192.168.137.1";
const uint16_t MQTT_PORT = 1883;

const char* TOPIC_LUMINOSIDADE_PUB = "casa/externo/luminosidade";
const char* TOPIC_TEMPERATURA_PUB  = "casa/externo/temperatura";

const char* TOPIC_LUMINOSIDADE_SUB = "casa/externo/luminosidade";
const char* TOPIC_TEMPERATURA_SUB  = "casa/sala/temperatura";

const int PIN_LIGHT = 18;
const int PIN_AC    = 19;

// 10 minutes in milliseconds
const unsigned long TEMP_OFF_MS = 10UL * 60UL * 1000UL;

WiFiClient espClient;
PubSubClient mqtt(espClient);

unsigned long lastPublishMs = 0;
const unsigned long PUBLISH_INTERVAL_MS = 1000UL; // 1s

// For temperature <20 timeout tracking
bool temp_below20 = false;
unsigned long below20_start_ms = 0;

void setLight(bool on) {
  digitalWrite(PIN_LIGHT, on ? HIGH : LOW);
}

void setAC(bool on) {
  digitalWrite(PIN_AC, on ? HIGH : LOW);
  if (!on) {
    // reset timer AC
    temp_below20 = false;
    below20_start_ms = 0;
  }
}

void connectWiFi() {
  Serial.printf("Connecting to WiFi '%s'...\n", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    Serial.print(".");
  }
  Serial.printf("\nConnected! IP: %s\n", WiFi.localIP().toString().c_str());
}

void mqttReconnect() {
  while (!mqtt.connected()) {
    Serial.print("Connecting to MQTT broker ");
    Serial.print(MQTT_BROKER);
    Serial.print(":");
    Serial.print(MQTT_PORT);
    Serial.print(" ... ");
    if (mqtt.connect("ESP32_Client")) {
      Serial.println("connected");
      // subscribe to required topics
      mqtt.subscribe(TOPIC_LUMINOSIDADE_SUB);
      mqtt.subscribe(TOPIC_TEMPERATURA_SUB);
      // Note: user asked to subscribe to casa/sala/temperatura; we're subscribing that exactly.
      // We also subscribe to luminosidade.
    } else {
      Serial.print("failed, rc=");
      Serial.print(mqtt.state());
      Serial.println(" - retrying in 2s");
      delay(2000);
    }
  }
}

void mqttCallback(char* topic, byte* payload, unsigned int length) {
  // copy payload to null-terminated string
  char msgbuf[64];
  if (length >= sizeof(msgbuf)) length = sizeof(msgbuf) - 1;
  memcpy(msgbuf, payload, length);
  msgbuf[length] = '\0';

  float value = atof(msgbuf);
  String t = String(topic);

  Serial.printf("MQTT recv topic='%s' payload='%s' -> value=%.2f\n", topic, msgbuf, value);

  if (t.equals(String(TOPIC_LUMINOSIDADE_SUB))) {
    // luminosity handling
    if (value < 3.0f) {
      setLight(true);
    } else {
      setLight(false);
    }
  } else if (t.equals(String(TOPIC_TEMPERATURA_SUB))) {
    // temperature handling
    if (value > 23.0f) {
      setAC(true);
      // reset below20 tracking because AC forced on by high temp
      temp_below20 = false;
      below20_start_ms = 0;
    } else if (value < 20.0f) {
      // start counting if not started
      if (!temp_below20) {
        temp_below20 = true;
        below20_start_ms = millis();
        Serial.println("Temperatura <20°C -> iniciando contagem");
      } else {
        // already counting, check elapsed
        unsigned long elapsed = millis() - below20_start_ms;
        if (elapsed >= TEMP_OFF_MS) {
          Serial.println("Temperatura <20°C por 10 minutos -> desligando AC");
          setAC(false);
          temp_below20 = false;
          below20_start_ms = 0;
        } else {
          // still waiting
          unsigned long remaining = (TEMP_OFF_MS - elapsed) / 1000;
          Serial.printf("Temperatura <20°C por %lus (aguardando %lus)\n", elapsed/1000, remaining);
        }
      }
    } else {
      // between 20 and 23 => reset below20 counter
      if (temp_below20) {
        Serial.println("Temperatura voltou >=20°C -> resetando contagem");
        temp_below20 = false;
        below20_start_ms = 0;
      }
      // do NOT turn off AC here (only by timeout or manual)
    }
  } else {
    Serial.println("Tópico desconhecido");
  }
}

void setup() {
  Serial.begin(115200);
  delay(100);

  pinMode(PIN_LIGHT, OUTPUT);
  pinMode(PIN_AC, OUTPUT);
  setLight(false);
  setAC(false);

  // seed RNG
  randomSeed(esp_random());

  connectWiFi();

  mqtt.setServer(MQTT_BROKER, MQTT_PORT);
  mqtt.setCallback(mqttCallback);

  mqttReconnect();
}

void loop() {
  if (!mqtt.connected()) {
    mqttReconnect();
  }
  mqtt.loop();

  unsigned long now = millis();
  if (now - lastPublishMs >= PUBLISH_INTERVAL_MS) {
    lastPublishMs = now;

    // simulate luminosity 0..10
    int lum = random(0, 11); // [0,10]
    char lumBuf[16];
    snprintf(lumBuf, sizeof(lumBuf), "%d", lum);
    mqtt.publish(TOPIC_LUMINOSIDADE_PUB, lumBuf);

    // simulate temperature -3..45
    int temp = random(-3, 46); // -3..45 inclusive (random upper bound exclusive, so 46)
    char tmpBuf[16];
    snprintf(tmpBuf, sizeof(tmpBuf), "%d", temp);
    mqtt.publish(TOPIC_TEMPERATURA_PUB, tmpBuf);

    Serial.printf("Published lum=%s temp=%s\n", lumBuf, tmpBuf);
  }

  // also check below20 time expiration in case no further temp messages are received
  if (temp_below20 && below20_start_ms > 0) {
    unsigned long elapsed = millis() - below20_start_ms;
    if (elapsed >= TEMP_OFF_MS) {
      Serial.println("Timeout local detectado: temperatura <20 por 10 minutos -> desligando AC");
      setAC(false);
      temp_below20 = false;
      below20_start_ms = 0;
    }
  }
}
