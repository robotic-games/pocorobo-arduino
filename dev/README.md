# dev/ — 開発時の検証用スケッチ

ボードパッケージ開発中に実機で使った検証用の置き場。`libraries/Pocorobo/examples/` の例題(利用者向け)とは別物で、配布パッケージには含めない。

- `selftest/PocoSelfTest/`: 実機の各デバイス(モータ・サーボ・LED・ブザー・エンコーダ)を順に動かす自己診断スケッチ
- `spike/PocoroboSpike/`: ライブラリ化前のスパイク(`PocoDevices.*` `pins_standard.h` を同梱)
- `recovery/`: 検証で書き換えた本体を元に戻すための本体ファームウェア(`*.bin` は git 管理外。pocorobo リポジトリのリリースから取得)

ホスト側の単体テスト(ESP-IDF 不要)は `tests/host/build.sh`。
