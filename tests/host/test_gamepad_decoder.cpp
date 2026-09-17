// PocoGamepadDecoder のホストユニットテスト
//
// 主眼は「スティックの軸を -1.0〜1.0 に正規化したときの端点と中立点」。
// ポコスクリプトの「スティックの値」は VirtualMachine が `軸 * 100` で -100〜100 として
// 公開しており、ドキュメント（docs/STUDIO_GUIDE.md）も -100〜100 と説明している。
// つまり「倒し切ったら厳密に ±1.0」「触っていなければ厳密に 0.0」がデコーダの契約である。
//
// ここを浮動小数の厳密比較で固定するのは意図的。ポコスクリプトの EQ 命令は誤差を
// 許容しない生の `==` であり、端点が 1 ULP でもずれると利用者の「＝ 100」が成立しなく
// なるため、「おおむね 1.0」では契約として不足する。
//
// 軸の割り当て（どのバイトがどの軸か）も併せて固定し、正規化の変更で取り違えが
// 起きていないことを保証する。
#include <doctest/doctest.h>

#include <array>
#include <cstdint>

#include "internal/PocoGamepadDecoder.h"

namespace {

// エレコム JC-U3912TBK: 6 バイト。byte2=左X, byte3=左Y, byte4/5=右スティック
// 中立は 0x80。ボタン・ハットは中立値（byte0=0, byte1 の上位 4bit = 8）にしておく。
std::array<uint8_t, 6> elecomReport(uint8_t b2, uint8_t b3, uint8_t b4, uint8_t b5) {
  return {0x00, 0x80, b2, b3, b4, b5};
}

// XInput（8BitDo Ultimate 2C / Flydigi DUNE FOX のドングル）: 20 バイト
// byte6-7=左X, byte8-9=左Y, byte10-11=右X, byte12-13=右Y（いずれも 16bit LE 符号付き）
std::array<uint8_t, 20> xboxReport(int16_t lx, int16_t ly, int16_t rx, int16_t ry) {
  std::array<uint8_t, 20> report{};
  report[0] = 0x00;
  report[1] = 0x14;
  const auto put = [&report](size_t at, int16_t v) {
    const auto u    = static_cast<uint16_t>(v);
    report[at]      = static_cast<uint8_t>(u & 0xFF);
    report[at + 1]  = static_cast<uint8_t>((u >> 8) & 0xFF);
  };
  put(6, lx);
  put(8, ly);
  put(10, rx);
  put(12, ry);
  return report;
}

// HORIPAD STEAM: 48 バイト・先頭に Report ID 0x07
// byte1=左X, byte2=左Y, byte3=右X, byte4=右Y。中立は 0x80、byte5 下位 4bit のハットは 8=中立
std::array<uint8_t, 48> horipadReport(uint8_t b1, uint8_t b2, uint8_t b3, uint8_t b4) {
  std::array<uint8_t, 48> report{};
  report[0] = 0x07;
  report[1] = b1;
  report[2] = b2;
  report[3] = b3;
  report[4] = b4;
  report[5] = 0x08;
  return report;
}

}  // namespace

TEST_CASE("エレコム: スティックを触っていなければ全軸が厳密に 0") {
  const auto report = elecomReport(0x80, 0x80, 0x80, 0x80);
  const auto state  = PocoGamepadDecoder::decode(report.data(), static_cast<int>(report.size()));

  REQUIRE(state.has_value());
  CHECK(state->axes[0] == 0.0F);
  CHECK(state->axes[1] == 0.0F);
  CHECK(state->axes[2] == 0.0F);
  CHECK(state->axes[3] == 0.0F);
}

TEST_CASE("エレコム: 倒し切ったら厳密に ±1.0") {
  SUBCASE("正の端（右・手前）") {
    const auto report = elecomReport(0xFF, 0xFF, 0xFF, 0xFF);
    const auto state  = PocoGamepadDecoder::decode(report.data(), static_cast<int>(report.size()));

    REQUIRE(state.has_value());
    CHECK(state->axes[0] == 1.0F);
    CHECK(state->axes[1] == 1.0F);
    CHECK(state->axes[2] == 1.0F);
    CHECK(state->axes[3] == 1.0F);
  }

  SUBCASE("負の端（左・前）") {
    const auto report = elecomReport(0x00, 0x00, 0x00, 0x00);
    const auto state  = PocoGamepadDecoder::decode(report.data(), static_cast<int>(report.size()));

    REQUIRE(state.has_value());
    CHECK(state->axes[0] == -1.0F);
    CHECK(state->axes[1] == -1.0F);
    CHECK(state->axes[2] == -1.0F);
    CHECK(state->axes[3] == -1.0F);
  }
}

TEST_CASE("エレコム: 軸の割り当ては byte2=左X / byte3=左Y / byte4,5=右スティック") {
  const auto report = elecomReport(0xFF, 0x80, 0x80, 0x80);
  const auto state  = PocoGamepadDecoder::decode(report.data(), static_cast<int>(report.size()));

  REQUIRE(state.has_value());
  CHECK(state->axes[0] == 1.0F);
  CHECK(state->axes[1] == 0.0F);
  CHECK(state->axes[2] == 0.0F);
  CHECK(state->axes[3] == 0.0F);
}

TEST_CASE("XInput: スティックを触っていなければ全軸が厳密に 0") {
  const auto report = xboxReport(0, 0, 0, 0);
  const auto state  = PocoGamepadDecoder::decode(report.data(), static_cast<int>(report.size()));

  REQUIRE(state.has_value());
  CHECK(state->axes[0] == 0.0F);
  CHECK(state->axes[1] == 0.0F);
  CHECK(state->axes[2] == 0.0F);
  CHECK(state->axes[3] == 0.0F);
}

TEST_CASE("XInput: 倒し切ったら厳密に ±1.0（Y 軸は上が負になるよう反転する）") {
  SUBCASE("生値の正の端（右・上）") {
    const auto report = xboxReport(32767, 32767, 32767, 32767);
    const auto state  = PocoGamepadDecoder::decode(report.data(), static_cast<int>(report.size()));

    REQUIRE(state.has_value());
    CHECK(state->axes[0] == 1.0F);   // 右
    CHECK(state->axes[1] == -1.0F);  // 上（反転）
    CHECK(state->axes[2] == 1.0F);
    CHECK(state->axes[3] == -1.0F);
  }

  SUBCASE("生値の負の端（左・下）") {
    const auto report = xboxReport(-32768, -32768, -32768, -32768);
    const auto state  = PocoGamepadDecoder::decode(report.data(), static_cast<int>(report.size()));

    REQUIRE(state.has_value());
    CHECK(state->axes[0] == -1.0F);  // 左
    CHECK(state->axes[1] == 1.0F);   // 下（反転）
    CHECK(state->axes[2] == -1.0F);
    CHECK(state->axes[3] == 1.0F);
  }
}

TEST_CASE("XInput: 軸の割り当ては byte6-7=左X / byte8-9=左Y / byte10-11=右X / byte12-13=右Y") {
  const auto report = xboxReport(32767, 0, 0, 0);
  const auto state  = PocoGamepadDecoder::decode(report.data(), static_cast<int>(report.size()));

  REQUIRE(state.has_value());
  CHECK(state->axes[0] == 1.0F);
  CHECK(state->axes[1] == 0.0F);
  CHECK(state->axes[2] == 0.0F);
  CHECK(state->axes[3] == 0.0F);
}

TEST_CASE("HORIPAD: スティックを触っていなければ全軸が厳密に 0") {
  const auto report = horipadReport(0x80, 0x80, 0x80, 0x80);
  const auto state  = PocoGamepadDecoder::decode(report.data(), static_cast<int>(report.size()));

  REQUIRE(state.has_value());
  CHECK(state->axes[0] == 0.0F);
  CHECK(state->axes[1] == 0.0F);
  CHECK(state->axes[2] == 0.0F);
  CHECK(state->axes[3] == 0.0F);
}

TEST_CASE("HORIPAD: 倒し切ったら厳密に ±1.0") {
  SUBCASE("正の端") {
    const auto report = horipadReport(0xFF, 0xFF, 0xFF, 0xFF);
    const auto state  = PocoGamepadDecoder::decode(report.data(), static_cast<int>(report.size()));

    REQUIRE(state.has_value());
    CHECK(state->axes[0] == 1.0F);
    CHECK(state->axes[1] == 1.0F);
    CHECK(state->axes[2] == 1.0F);
    CHECK(state->axes[3] == 1.0F);
  }

  SUBCASE("負の端") {
    const auto report = horipadReport(0x00, 0x00, 0x00, 0x00);
    const auto state  = PocoGamepadDecoder::decode(report.data(), static_cast<int>(report.size()));

    REQUIRE(state.has_value());
    CHECK(state->axes[0] == -1.0F);
    CHECK(state->axes[1] == -1.0F);
    CHECK(state->axes[2] == -1.0F);
    CHECK(state->axes[3] == -1.0F);
  }
}

TEST_CASE("対応しないレポート長は nullopt（直近状態を維持させる）") {
  const std::array<uint8_t, 7> unknown{};
  CHECK_FALSE(PocoGamepadDecoder::decode(unknown.data(), static_cast<int>(unknown.size())).has_value());
}
