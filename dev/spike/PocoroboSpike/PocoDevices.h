// ポコロボの装置制御(技術検証用)
// サーボ・DC モータ・RGB LED・ブザー・エンコーダ・USB 切替をまとめて扱う。
//
// 使い方:
//   Poco.begin();                    // setup() の最初に呼ぶ
//   Poco.servo(0).angle(90);         // 角度 0〜180 度(90 度 = 1500 µs)
//   Poco.servo(0).pulse(1500);       // パルス幅 500〜2500 µs
//   Poco.motor(0).run(50);           // 速度 -100〜100 %(負で逆転)
//   Poco.led.set(100, 0, 0);         // 各 0〜100
//   Poco.buzzer.tone(440);           // 100〜10000 Hz(0 以下で停止)
//   Poco.buzzer.off();
//   Poco.encoder(0).count();         // 累積カウント(正転で増加・逆転で減少)
//   Poco.encoder(0).reset();
//   Poco.stop();                     // 全装置を初期状態へ
#pragma once

#include <Arduino.h>

#include "driver/mcpwm_prelude.h"
#include "driver/pulse_cnt.h"
#include "pins_standard.h"

// サーボ 1 本(LEDC 50 Hz・13 bit)
class PocoServo {
public:
  // 角度を設定(0〜180 度、範囲外はクランプ。0 度 = 500 µs、90 度 = 1500 µs、180 度 = 2500 µs)
  bool angle(float deg);

  // パルス幅を設定(500〜2500 µs、範囲外はクランプ)
  bool pulse(float us);

  // PWM 出力を止める(デューティ 0 でピンを LOW に固定)
  void stop();

  // 現在のパルス幅(µs)。停止中は 0
  float pulseUs() const { return m_pulseUs; }

private:
  friend class PocoDevices;
  bool begin(uint8_t id);

  uint8_t m_id      = 0xFF;  // 0xFF は未初期化(すべての操作が失敗する)
  float   m_pulseUs = 0.0f;
};

// DC モータ 1 台。正方向は LEDC、負方向は MCPWM で PWM を出す(どちらも 50 Hz)
class PocoMotor {
public:
  // 速度を設定(-100〜100 %、範囲外はクランプ。0 で停止)
  bool run(float percent);

  // 現在の速度(%)
  float percent() const { return m_percent; }

private:
  friend class PocoDevices;
  bool begin(uint8_t id, mcpwm_timer_handle_t timer, int group);

  uint8_t             m_id      = 0xFF;
  float               m_percent = 0.0f;
  mcpwm_oper_handle_t m_oper    = nullptr;
  mcpwm_cmpr_handle_t m_cmpr    = nullptr;
  mcpwm_gen_handle_t  m_gen     = nullptr;
};

// RGB LED(1 個)
class PocoLed {
public:
  // 色を設定(各 0〜100、範囲外はクランプ)
  void set(float r, float g, float b);

  // 消灯
  void off() { set(0.0f, 0.0f, 0.0f); }

  float r() const { return m_r; }
  float g() const { return m_g; }
  float b() const { return m_b; }

private:
  float m_r = 0.0f;
  float m_g = 0.0f;
  float m_b = 0.0f;
};

// ブザー(MCPWM で周波数可変の 50 % デューティ矩形波)
class PocoBuzzer {
public:
  // 鳴らす(100〜10000 Hz、範囲外はクランプ。0 以下で停止)
  bool tone(float hz);

  // 止める(出力を LOW に固定)
  bool off();

  // 現在の周波数(Hz)。停止中は 0
  float frequency() const { return m_hz; }

private:
  friend class PocoDevices;
  bool begin();

  float                m_hz    = 0.0f;
  mcpwm_timer_handle_t m_timer = nullptr;
  mcpwm_oper_handle_t  m_oper  = nullptr;
  mcpwm_cmpr_handle_t  m_cmpr  = nullptr;
  mcpwm_gen_handle_t   m_gen   = nullptr;
};

// エンコーダ 1 ch(PCNT で直交 4 逓倍デコード)
class PocoEncoder {
public:
  // 累積カウント(符号付き、reset() からの相対値)。未初期化なら 0
  // 16 bit カウンタの桁あふれはドライバが累積補償する
  int count() const;

  // カウントを 0 に戻す
  void reset();

private:
  friend class PocoDevices;
  bool begin(uint8_t id);

  pcnt_unit_handle_t    m_unit    = nullptr;
  pcnt_channel_handle_t m_chan[2] = {nullptr, nullptr};
};

// 全装置のまとめ。グローバル変数 Poco を使う
class PocoDevices {
public:
  // 全装置を初期化する。USB 切替を Type-C 側に固定してから各装置を初期化する
  // 1 つでも失敗したら false(失敗した装置の操作は無効になるが、他は使える)
  bool begin();

  // id が範囲外のときは操作が無効なダミーを返す
  PocoServo&   servo(uint8_t id);
  PocoMotor&   motor(uint8_t id);
  PocoEncoder& encoder(uint8_t id);

  PocoLed    led;
  PocoBuzzer buzzer;

  // 全装置を初期状態へ(サーボ: PWM 停止、モータ: 0、LED: 消灯、ブザー: 停止、エンコーダ: 0)
  void stop();

private:
  bool beginServos();
  bool beginMotors();
  bool beginEncoders();

  // モータ逆方向 PWM の MCPWM タイマ(グループごとに 1 本)
  static constexpr int kMotorMcpwmGroups = (POCOROBO_MOTOR_COUNT > 3) ? 2 : 1;

  PocoServo            m_servos[POCOROBO_SERVO_COUNT];
  PocoMotor            m_motors[POCOROBO_MOTOR_COUNT];
  PocoEncoder          m_encoders[POCOROBO_ENCODER_COUNT];
  mcpwm_timer_handle_t m_motorTimer[kMotorMcpwmGroups] = {};
  bool                 m_began                         = false;
};

extern PocoDevices Poco;
