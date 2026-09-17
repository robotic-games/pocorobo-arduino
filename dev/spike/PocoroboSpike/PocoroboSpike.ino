// ポコロボ 装置制御の技術検証スケッチ
// setup() でセルフテストを順に実行し、結果をシリアル(115200)に出す。loop() は生存表示
#include "PocoDevices.h"
#include "pins_standard.h"

namespace {
// サーボ 90 度 = 1500 µs を 50 Hz・13 bit のデューティにしたときの期待値(1500 / 20000 × 8191 ≈ 614)
constexpr uint32_t kServoCenterDutyExpected = static_cast<uint32_t>((1500.0f / 20000.0f) * 8191.0f);

// LEDC の空きチャネル確認に使う、装置に割り当てていない GPIO
constexpr uint8_t kSpareLedcPin = 3;

const char* okng(bool ok) {
  return ok ? "OK" : "NG";
}
}  // namespace

void setup() {
  // USB 切替を先に Type-C 側へ固定してから各装置を初期化する(シリアルより前に行う)
  const bool beginOk = Poco.begin();

  pinMode(PIN_BUTTON, INPUT_PULLUP);  // 押すと LOW

  Serial.begin(115200);
  const uint32_t waitStart = millis();
  while (!Serial && millis() - waitStart < 3000) {
    delay(10);
  }

  // 1. 開始表示
  Serial.println("SELFTEST START");
  Serial.println(POCOROBO_BOARD_NAME);
  Serial.printf("[0] Poco.begin: %s\n", okng(beginOk));

  // 2. サーボ 0 を 90 度にして LEDC のデューティを読む
  Poco.servo(0).angle(90.0f);
  const uint32_t servoDuty = ledcRead(PIN_SERVO[0]);
  Serial.printf("[2] servo0 90deg: ledcRead=%lu expected=%lu : %s\n",
    static_cast<unsigned long>(servoDuty), static_cast<unsigned long>(kServoCenterDutyExpected),
    okng(servoDuty == kServoCenterDutyExpected));

  // 3. モータ 0 を正転・逆転させてエンコーダ 0 の増減を見る
  Poco.encoder(0).reset();
  Poco.motor(0).run(50.0f);
  delay(1000);
  Poco.motor(0).run(0.0f);
  const int countForward = Poco.encoder(0).count();
  Serial.printf("[3] motor0 +50%% 1s -> encoder0=%d : %s\n", countForward, okng(countForward > 0));

  Poco.motor(0).run(-50.0f);
  delay(1000);
  Poco.motor(0).run(0.0f);
  const int countReverse = Poco.encoder(0).count();
  Serial.printf("[3] motor0 -50%% 1s -> encoder0=%d : %s\n", countReverse, okng(countReverse < countForward));

  // 4. LED・ブザー・サーボの動作(目視・聴覚で確認)
  Serial.println("[4] LED red->green->blue, buzzer 440Hz 0.5s, servo0 0->180->90deg: 目視・聴覚で確認");
  Poco.led.set(100.0f, 0.0f, 0.0f);
  delay(300);
  Poco.led.set(0.0f, 100.0f, 0.0f);
  delay(300);
  Poco.led.set(0.0f, 0.0f, 100.0f);
  delay(300);
  Poco.led.off();

  Poco.buzzer.tone(440.0f);
  delay(500);
  Poco.buzzer.off();

  Poco.servo(0).angle(0.0f);
  delay(500);
  Poco.servo(0).angle(180.0f);
  delay(500);
  Poco.servo(0).angle(90.0f);
  delay(500);

  // 5. LEDC の空きチャネル確認(サーボ 4 + モータ正方向 4 を割り当てた後に 1 本追加できるか)
  const bool spareOk = ledcAttach(kSpareLedcPin, 1000, 8);
  Serial.printf("[5] ledcAttach(GPIO%u, 1000Hz, 8bit) after 8 channels: %s\n", kSpareLedcPin, spareOk ? "success" : "failure");
  if (spareOk) {
    ledcDetach(kSpareLedcPin);
  }

  // 6. 終了表示
  Serial.println("SELFTEST DONE");
}

void loop() {
  // 生存表示: LED を 1 秒周期で薄く点滅し、ボタンの状態を 1 秒ごとに出す
  Poco.led.set(3.0f, 3.0f, 3.0f);
  delay(500);
  Poco.led.off();
  delay(500);
  Serial.printf("button=%d\n", digitalRead(PIN_BUTTON));
}
