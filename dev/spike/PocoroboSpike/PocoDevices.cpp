// ポコロボの装置制御(技術検証用)の実装
#include "PocoDevices.h"

#include <algorithm>
#include <cmath>

#include "esp_err.h"

namespace {
// サーボ・モータ正方向 PWM(LEDC)の共通設定: 50 Hz・13 bit
constexpr uint32_t kPwmFrequencyHz    = 50;
constexpr uint8_t  kPwmResolutionBits = 13;
constexpr uint32_t kPwmMaxValue       = 8191;      // 2^13 - 1
constexpr float    kPwmPeriodUs       = 20000.0f;  // 50 Hz = 20 ms

// モータ逆方向 PWM(MCPWM)の設定: 1 MHz / 20000 ticks = 50 Hz(タイマは 16 bit なので 1 MHz に抑える)
constexpr uint32_t kMotorMcpwmResolutionHz = 1000000;
constexpr uint32_t kMotorMcpwmPeriodTicks  = 20000;

// ブザー(MCPWM)の設定: 1 MHz 分解能。周期は tone() で周波数から決める
constexpr uint32_t kBuzzerMcpwmResolutionHz  = 1000000;
constexpr uint32_t kBuzzerInitialPeriodTicks = 1000;  // 初期値 1 kHz
constexpr int      kBuzzerMcpwmGroup         = 1;

// エンコーダ(PCNT)の設定
constexpr uint32_t kEncoderGlitchNs = 1000;    // 1 µs 未満のパルスはノイズとして無視
constexpr int      kEncoderPcntHigh = 32767;   // 16 bit カウンタの上限(ここで桁あふれを累積補償)
constexpr int      kEncoderPcntLow  = -32768;  // 16 bit カウンタの下限

// モータ i が使う MCPWM グループ。1 グループにオペレータは 3 個までなので、4 台目からグループ 1
constexpr int motorGroup(int i) {
  return (i < 3) ? 0 : 1;
}

// パルス幅(µs)を 13 bit デューティに変換
int microsecondsToDuty(float pulseUs) {
  return static_cast<int>((pulseUs / kPwmPeriodUs) * kPwmMaxValue);
}

// 操作が無効なダミー(id 範囲外のときに返す)
PocoServo   s_invalidServo;
PocoMotor   s_invalidMotor;
PocoEncoder s_invalidEncoder;
}  // namespace

// ESP-IDF の戻り値を確認し、失敗ならログを出して false で抜ける
#define POCO_CHECK(expr, what)                             \
  do {                                                     \
    esp_err_t err_ = (expr);                               \
    if (err_ != ESP_OK) {                                  \
      log_e("%s failed: %s", what, esp_err_to_name(err_)); \
      return false;                                        \
    }                                                      \
  } while (0)

PocoDevices Poco;

// ---------------------------------------------------------------- サーボ

bool PocoServo::begin(uint8_t id) {
  if (!ledcAttach(PIN_SERVO[id], kPwmFrequencyHz, kPwmResolutionBits)) {
    log_e("servo %u: ledcAttach failed (pin %u)", id, PIN_SERVO[id]);
    return false;
  }
  // 命令が来るまで無出力
  ledcWrite(PIN_SERVO[id], 0);
  m_id      = id;
  m_pulseUs = 0.0f;
  return true;
}

bool PocoServo::angle(float deg) {
  deg = std::clamp(deg, 0.0f, 180.0f);
  return pulse(500.0f + (deg / 180.0f) * 2000.0f);
}

bool PocoServo::pulse(float us) {
  if (m_id >= POCOROBO_SERVO_COUNT) {
    return false;
  }
  us        = std::clamp(us, 500.0f, 2500.0f);
  m_pulseUs = us;
  return ledcWrite(PIN_SERVO[m_id], microsecondsToDuty(us));
}

void PocoServo::stop() {
  if (m_id >= POCOROBO_SERVO_COUNT) {
    return;
  }
  m_pulseUs = 0.0f;
  ledcWrite(PIN_SERVO[m_id], 0);
}

// ---------------------------------------------------------------- DC モータ

bool PocoMotor::begin(uint8_t id, mcpwm_timer_handle_t timer, int group) {
  if (timer == nullptr) {
    return false;
  }

  // 正方向: LEDC
  if (!ledcAttach(PIN_MOTOR_FWD[id], kPwmFrequencyHz, kPwmResolutionBits)) {
    log_e("motor %u: ledcAttach failed (pin %u)", id, PIN_MOTOR_FWD[id]);
    return false;
  }
  ledcWrite(PIN_MOTOR_FWD[id], 0);

  // 負方向: MCPWM(オペレータ → コンパレータ → ジェネレータ)
  mcpwm_operator_config_t operConfig = {
    .group_id      = group,
    .intr_priority = 0,
    .flags         = {}};
  POCO_CHECK(mcpwm_new_operator(&operConfig, &m_oper), "motor operator");
  POCO_CHECK(mcpwm_operator_connect_timer(m_oper, timer), "motor operator connect");

  mcpwm_comparator_config_t cmprConfig = {
    .intr_priority = 0,
    .flags         = {}};
  POCO_CHECK(mcpwm_new_comparator(m_oper, &cmprConfig, &m_cmpr), "motor comparator");

  mcpwm_generator_config_t genConfig = {
    .gen_gpio_num = PIN_MOTOR_REV[id],
    .flags        = {}};
  POCO_CHECK(mcpwm_new_generator(m_oper, &genConfig, &m_gen), "motor generator");

  // 波形: カウンタ 0 で HIGH、比較一致で LOW
  POCO_CHECK(mcpwm_generator_set_action_on_timer_event(m_gen,
               MCPWM_GEN_TIMER_EVENT_ACTION(MCPWM_TIMER_DIRECTION_UP, MCPWM_TIMER_EVENT_EMPTY, MCPWM_GEN_ACTION_HIGH)),
    "motor timer action");
  POCO_CHECK(mcpwm_generator_set_action_on_compare_event(m_gen,
               MCPWM_GEN_COMPARE_EVENT_ACTION(MCPWM_TIMER_DIRECTION_UP, m_cmpr, MCPWM_GEN_ACTION_LOW)),
    "motor compare action");

  // 初期デューティ 0
  POCO_CHECK(mcpwm_comparator_set_compare_value(m_cmpr, 0), "motor initial duty");

  m_id      = id;
  m_percent = 0.0f;
  return true;
}

bool PocoMotor::run(float percent) {
  if (m_id >= POCOROBO_MOTOR_COUNT) {
    return false;
  }
  percent   = std::clamp(percent, -100.0f, 100.0f);
  m_percent = percent;

  // デューティ(0〜8191)。正なら正方向ピン、負なら逆方向ピンに出し、もう一方は 0
  auto     duty    = static_cast<uint32_t>((std::abs(percent) * kPwmMaxValue) / 100.0f);
  uint32_t fwdDuty = (percent > 0.0f) ? duty : 0;
  uint32_t revDuty = (percent < 0.0f) ? duty : 0;

  if (!ledcWrite(PIN_MOTOR_FWD[m_id], fwdDuty)) {
    log_e("motor %u: ledcWrite failed", m_id);
    return false;
  }

  // 逆方向は MCPWM の 0〜20000 ticks にスケール変換
  uint32_t revTicks = (revDuty * kMotorMcpwmPeriodTicks) / kPwmMaxValue;
  POCO_CHECK(mcpwm_comparator_set_compare_value(m_cmpr, revTicks), "motor reverse duty");
  return true;
}

// ---------------------------------------------------------------- RGB LED

void PocoLed::set(float r, float g, float b) {
  m_r = std::clamp(r, 0.0f, 100.0f);
  m_g = std::clamp(g, 0.0f, 100.0f);
  m_b = std::clamp(b, 0.0f, 100.0f);

  // 0〜100 を 0〜255 に換算
  rgbLedWrite(PIN_LED,
    static_cast<uint8_t>(m_r * 2.55f),
    static_cast<uint8_t>(m_g * 2.55f),
    static_cast<uint8_t>(m_b * 2.55f));
}

// ---------------------------------------------------------------- ブザー

bool PocoBuzzer::begin() {
  mcpwm_timer_config_t timerConfig = {
    .group_id      = kBuzzerMcpwmGroup,
    .clk_src       = MCPWM_TIMER_CLK_SRC_DEFAULT,
    .resolution_hz = kBuzzerMcpwmResolutionHz,
    .count_mode    = MCPWM_TIMER_COUNT_MODE_UP,
    .period_ticks  = kBuzzerInitialPeriodTicks,
    .intr_priority = 0,
    .flags         = {}};
  POCO_CHECK(mcpwm_new_timer(&timerConfig, &m_timer), "buzzer timer");

  mcpwm_operator_config_t operConfig = {
    .group_id      = kBuzzerMcpwmGroup,
    .intr_priority = 0,
    .flags         = {}};
  POCO_CHECK(mcpwm_new_operator(&operConfig, &m_oper), "buzzer operator");
  POCO_CHECK(mcpwm_operator_connect_timer(m_oper, m_timer), "buzzer operator connect");

  mcpwm_comparator_config_t cmprConfig = {
    .intr_priority = 0,
    .flags         = {}};
  POCO_CHECK(mcpwm_new_comparator(m_oper, &cmprConfig, &m_cmpr), "buzzer comparator");

  mcpwm_generator_config_t genConfig = {
    .gen_gpio_num = PIN_BUZZER,
    .flags        = {}};
  POCO_CHECK(mcpwm_new_generator(m_oper, &genConfig, &m_gen), "buzzer generator");

  // 波形: カウンタ 0 で HIGH、比較一致で LOW
  POCO_CHECK(mcpwm_generator_set_action_on_timer_event(m_gen,
               MCPWM_GEN_TIMER_EVENT_ACTION(MCPWM_TIMER_DIRECTION_UP, MCPWM_TIMER_EVENT_EMPTY, MCPWM_GEN_ACTION_HIGH)),
    "buzzer timer action");
  POCO_CHECK(mcpwm_generator_set_action_on_compare_event(m_gen,
               MCPWM_GEN_COMPARE_EVENT_ACTION(MCPWM_TIMER_DIRECTION_UP, m_cmpr, MCPWM_GEN_ACTION_LOW)),
    "buzzer compare action");

  // 初期状態: 出力を LOW に固定して無音
  POCO_CHECK(mcpwm_generator_set_force_level(m_gen, 0, true), "buzzer force low");

  POCO_CHECK(mcpwm_timer_enable(m_timer), "buzzer timer enable");
  POCO_CHECK(mcpwm_timer_start_stop(m_timer, MCPWM_TIMER_START_NO_STOP), "buzzer timer start");
  return true;
}

bool PocoBuzzer::tone(float hz) {
  if (m_gen == nullptr) {
    return false;
  }
  if (hz <= 0.0f) {
    return off();
  }

  hz   = std::clamp(hz, 100.0f, 10000.0f);
  m_hz = hz;

  // 周期 = 分解能 / 周波数、デューティ 50 %
  auto period = static_cast<uint32_t>(kBuzzerMcpwmResolutionHz / hz);
  POCO_CHECK(mcpwm_timer_set_period(m_timer, period), "buzzer period");
  POCO_CHECK(mcpwm_comparator_set_compare_value(m_cmpr, period / 2), "buzzer duty");

  // LOW 固定を解除して通常の PWM 出力に戻す
  POCO_CHECK(mcpwm_generator_set_force_level(m_gen, -1, true), "buzzer release");
  return true;
}

bool PocoBuzzer::off() {
  if (m_gen == nullptr) {
    return false;
  }
  m_hz = 0.0f;
  POCO_CHECK(mcpwm_generator_set_force_level(m_gen, 0, true), "buzzer force low");
  return true;
}

// ---------------------------------------------------------------- エンコーダ

bool PocoEncoder::begin(uint8_t id) {
  // ユニット作成(桁あふれを累積補償する)
  pcnt_unit_config_t unitConfig = {
    .low_limit     = kEncoderPcntLow,
    .high_limit    = kEncoderPcntHigh,
    .intr_priority = 0,
    .flags         = {.accum_count = true},
  };
  POCO_CHECK(pcnt_new_unit(&unitConfig, &m_unit), "encoder unit");

  // グリッチフィルタ
  pcnt_glitch_filter_config_t filterConfig = {.max_glitch_ns = kEncoderGlitchNs};
  POCO_CHECK(pcnt_unit_set_glitch_filter(m_unit, &filterConfig), "encoder glitch filter");

  const int aPin = PIN_ENCODER_A[id];
  const int bPin = PIN_ENCODER_B[id];

  // チャンネル 0: エッジ = A 相、レベル = B 相
  pcnt_chan_config_t chanAConfig = {
    .edge_gpio_num  = aPin,
    .level_gpio_num = bPin,
    .flags          = {},
  };
  POCO_CHECK(pcnt_new_channel(m_unit, &chanAConfig, &m_chan[0]), "encoder channel A");

  // チャンネル 1: エッジ = B 相、レベル = A 相
  pcnt_chan_config_t chanBConfig = {
    .edge_gpio_num  = bPin,
    .level_gpio_num = aPin,
    .flags          = {},
  };
  POCO_CHECK(pcnt_new_channel(m_unit, &chanBConfig, &m_chan[1]), "encoder channel B");

  // 直交 4 逓倍デコード(ESP-IDF のロータリーエンコーダ例と同じ設定)
  POCO_CHECK(pcnt_channel_set_edge_action(m_chan[0], PCNT_CHANNEL_EDGE_ACTION_DECREASE, PCNT_CHANNEL_EDGE_ACTION_INCREASE), "encoder edge A");
  POCO_CHECK(pcnt_channel_set_level_action(m_chan[0], PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE), "encoder level A");
  POCO_CHECK(pcnt_channel_set_edge_action(m_chan[1], PCNT_CHANNEL_EDGE_ACTION_INCREASE, PCNT_CHANNEL_EDGE_ACTION_DECREASE), "encoder edge B");
  POCO_CHECK(pcnt_channel_set_level_action(m_chan[1], PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE), "encoder level B");

  // 桁あふれ補償には上下限をウォッチポイントに登録しておく必要がある
  POCO_CHECK(pcnt_unit_add_watch_point(m_unit, kEncoderPcntHigh), "encoder watch high");
  POCO_CHECK(pcnt_unit_add_watch_point(m_unit, kEncoderPcntLow), "encoder watch low");

  POCO_CHECK(pcnt_unit_enable(m_unit), "encoder enable");
  POCO_CHECK(pcnt_unit_clear_count(m_unit), "encoder clear");
  POCO_CHECK(pcnt_unit_start(m_unit), "encoder start");
  return true;
}

int PocoEncoder::count() const {
  if (m_unit == nullptr) {
    return 0;
  }
  int value = 0;
  pcnt_unit_get_count(m_unit, &value);
  return value;
}

void PocoEncoder::reset() {
  if (m_unit == nullptr) {
    return;
  }
  pcnt_unit_clear_count(m_unit);
}

// ---------------------------------------------------------------- まとめ

bool PocoDevices::begin() {
  if (m_began) {
    return true;
  }
  m_began = true;

  // USB 切替を Type-C(パソコン)側に固定
  pinMode(PIN_USB_SELECT, OUTPUT);
  digitalWrite(PIN_USB_SELECT, LOW);

  bool ok = true;
  ok      = beginServos() && ok;
  ok      = beginMotors() && ok;
  led.off();  // 初回呼び出しで RMT が初期化され、消灯する
  ok = buzzer.begin() && ok;
  ok = beginEncoders() && ok;
  return ok;
}

bool PocoDevices::beginServos() {
  bool ok = true;
  for (uint8_t i = 0; i < POCOROBO_SERVO_COUNT; i++) {
    ok = m_servos[i].begin(i) && ok;
  }
  return ok;
}

bool PocoDevices::beginMotors() {
  // 逆方向 PWM の MCPWM タイマ(グループごとに 1 本)
  for (int grp = 0; grp < kMotorMcpwmGroups; grp++) {
    mcpwm_timer_config_t timerConfig = {
      .group_id      = grp,
      .clk_src       = MCPWM_TIMER_CLK_SRC_DEFAULT,
      .resolution_hz = kMotorMcpwmResolutionHz,
      .count_mode    = MCPWM_TIMER_COUNT_MODE_UP,
      .period_ticks  = kMotorMcpwmPeriodTicks,
      .intr_priority = 0,
      .flags         = {}};
    POCO_CHECK(mcpwm_new_timer(&timerConfig, &m_motorTimer[grp]), "motor timer");
  }

  bool ok = true;
  for (uint8_t i = 0; i < POCOROBO_MOTOR_COUNT; i++) {
    const int grp = motorGroup(i);
    ok            = m_motors[i].begin(i, m_motorTimer[grp], grp) && ok;
  }

  for (int grp = 0; grp < kMotorMcpwmGroups; grp++) {
    POCO_CHECK(mcpwm_timer_enable(m_motorTimer[grp]), "motor timer enable");
    POCO_CHECK(mcpwm_timer_start_stop(m_motorTimer[grp], MCPWM_TIMER_START_NO_STOP), "motor timer start");
  }
  return ok;
}

bool PocoDevices::beginEncoders() {
  bool ok = true;
  for (uint8_t i = 0; i < POCOROBO_ENCODER_COUNT; i++) {
    ok = m_encoders[i].begin(i) && ok;
  }
  return ok;
}

PocoServo& PocoDevices::servo(uint8_t id) {
  return (id < POCOROBO_SERVO_COUNT) ? m_servos[id] : s_invalidServo;
}

PocoMotor& PocoDevices::motor(uint8_t id) {
  return (id < POCOROBO_MOTOR_COUNT) ? m_motors[id] : s_invalidMotor;
}

PocoEncoder& PocoDevices::encoder(uint8_t id) {
  return (id < POCOROBO_ENCODER_COUNT) ? m_encoders[id] : s_invalidEncoder;
}

void PocoDevices::stop() {
  for (auto& servo : m_servos) {
    servo.stop();
  }
  for (auto& motor : m_motors) {
    (void)motor.run(0.0f);
  }
  led.off();
  (void)buzzer.off();
  for (auto& encoder : m_encoders) {
    encoder.reset();
  }
}
