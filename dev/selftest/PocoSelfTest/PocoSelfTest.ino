// 実機検証用のセルフテスト（ライブラリ版）。結果は Serial(115200) に出す
#include <Pocorobo.h>
#include <esp_ota_ops.h>

// 標準のプログラムから OTA で入れたときに自動確定させない（4 分後に無効化して元に戻す）
extern "C" bool verifyRollbackLater() { return true; }

void setup() {
  bool ok = Poco.begin();
  Serial.begin(115200);
  uint32_t t0 = millis();
  while (!Serial && millis() - t0 < 3000) delay(10);
  delay(300);
  Serial.println("SELFTEST START");
  { const esp_partition_t* run = esp_ota_get_running_partition();
    Serial.printf("running=%s reset_reason=%d\n", run ? run->label : "?", (int)esp_reset_reason()); }
  Serial.printf("board=%s begin=%s usb_select=%d button=%d\n", POCOROBO_BOARD_NAME, ok ? "OK" : "NG",
                digitalRead(PIN_USB_SELECT), digitalRead(PIN_BUTTON));

  // [1] サーボ 0 を 90 度 → LEDC のデューティ（13bit・50Hz なら 1500/20000*8191 ≈ 614）
  Poco.servo(0).angle(90);
  delay(100);
  uint32_t duty = ledcRead(PIN_SERVO[0]);
  Serial.printf("[1] servo0 90deg duty=%lu expect~614 %s\n", (unsigned long)duty, (duty >= 610 && duty <= 618) ? "OK" : "NG");

#if POCOROBO_HAS_ENCODER
  // [2] モータ 0 を +50% で 1 秒 → エンコーダ 0 が増える。-50% で 1 秒 → 減る
  Poco.encoder(0).reset();
  Poco.motor(0).run(50);  delay(1000);  Poco.motor(0).run(0);
  long c1 = Poco.encoder(0).count();
  delay(300);
  Poco.motor(0).run(-50); delay(1000);  Poco.motor(0).run(0);
  long c2 = Poco.encoder(0).count();
  Serial.printf("[2] motor0 +50%% -> enc0=%ld (%s), then -50%% -> enc0=%ld (%s)\n",
                c1, c1 > 0 ? "OK" : "NG", c2, c2 < c1 ? "OK" : "NG");
#endif

  // [3] 目視: LED 赤→緑→青、ブザー 440Hz 0.5 秒、サーボ 0 を 0→180→90 度
  Serial.println("[3] LED red/green/blue, buzzer 440Hz 0.5s, servo0 0->180->90 (visual)");
  Poco.led.set(100, 0, 0); delay(300); Poco.led.set(0, 100, 0); delay(300); Poco.led.set(0, 0, 100); delay(300); Poco.led.set(0, 0, 0);
#if POCOROBO_HAS_BUZZER
  Poco.buzzer.tone(440); delay(500); Poco.buzzer.off();
#endif
  Poco.servo(0).angle(0); delay(500); Poco.servo(0).angle(180); delay(500); Poco.servo(0).angle(90); delay(500);

  // [4] LEDC の空き（未配線の GPIO15 に attach できるか）
  bool freeCh = ledcAttach(15, 1000, 8);
  Serial.printf("[4] ledcAttach(15) %s\n", freeCh ? "success (LEDC free channel available)" : "failure (no free LEDC channel)");
  if (freeCh) ledcDetach(15);

  // [5] 専用コントローラ（標準のプログラムで済ませたペアリング情報が読めているか）
  Serial.printf("[5] controller paired=%d state=%d\n", Poco.controller.isPaired(), (int)Poco.controller.state());
  Serial.println("SELFTEST DONE");
}

void loop() {
  static uint32_t last = 0;
  if (millis() > 240000) {           // 4 分で元のプログラムへ戻す
    Serial.println("ROLLBACK: mark invalid and reboot");
    delay(100);
    esp_ota_mark_app_invalid_rollback_and_reboot();
  }
  if (millis() - last >= 1000) {
    last = millis();
    Serial.printf("t=%lu enc=", (unsigned long)(millis() / 1000));
#if POCOROBO_HAS_ENCODER
    for (int i = 0; i < POCOROBO_ENCODER_COUNT; i++) Serial.printf("%ld ", (long)Poco.encoder(i).count());
#endif
    Serial.printf("button=%d ctl: paired=%d connected=%d state=%d x=%d y=%d btn=", digitalRead(PIN_BUTTON),
                  Poco.controller.isPaired(), Poco.controller.isConnected(), (int)Poco.controller.state(),
                  Poco.controller.axis(0), Poco.controller.axis(1));
    for (int b = 0; b < 16; b++) if (Poco.controller.button(b)) Serial.printf("%d ", b);
    Serial.println();
  }
  Poco.led.set(0, 0, (millis() / 500) % 2 ? 10 : 0);   // 生存表示（青の弱い点滅）
  delay(20);
}
