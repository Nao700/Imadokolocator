# Cardputer 版（ESP32）

M5Stack の Cardputer ADV に GNSS 受信機をつなぎ、市区町村名、JCC / JCG、グリッドロケーター、POTA、SOTA と、
周辺の POTA / SOTA までの方位・距離を表示します。通信は一切せず、SD カードのデータだけで動きます。

Cardputer ADV の実機で、GNSS 付きの Cap での測位、市区町村名の表示、SD カード、キー、記録の再生、音のテストを確認しています。
Grove の受信機での測位、放送された災危通報の受信、以前の Cardputer での動作は、まだ実機で確認できていません。

## 必要なもの

- Cardputer ADV。以前の Cardputer でも動くように作ってありますが、受信機は Grove ポートにだけつなげます。
- GNSS 受信機。次のどちらかです。ポート、信号線の向き、通信速度（115200、9600、38400 bps）は自動で見つけます。

| つなぐ場所 | 例 | 災危通報 |
| --- | --- | --- |
| ADV の上部の拡張コネクター | Cap LoRa-1262 など、GNSS 付きの Cap（RX = G15、TX = G13） | GNSS のファームウェアが V6.3.8.0 以上なら出る（[下](#災危通報)） |
| Grove ポート（G1、G2） | M5Stack の GPS ユニットなど、3.3 V の UART で NMEA を出す受信機 | L1S に対応した u-blox の受信機か、V6.3.8.0 以上の AT6668 なら出る |

  USB でしかつなげない受信機は使えません。信号が 5 V の受信機は、故障の原因になるのでつながないでください。
- FAT32 の microSD カード（32 GB 以下）

## 入れ方

1. SD カードの一番上に `imadoko` フォルダーを作り、データを入れます。配布の ZIP なら、`SDカード` フォルダーの中身をそのままコピーします。

```
imadoko/muni.bin       市区町村と JCC / JCG
imadoko/parks.bin      自然公園の区域
imadoko/spots.bin      SOTA の山頂
imadoko/pota.bin       POTA の公園のリスト（下を参照）
imadoko/*.nmea         動作確認用の記録（なくてもよい）
```

2. ファームウェアを書き込みます。
   1. 電源スイッチを OFF にし、G0 ボタンを押しながら USB で PC につなぎ、つないだら放します。
   2. Chrome か Edge で <https://espressif.github.io/esptool-js/> を開き、「Connect」で USB のポートを選びます。
   3. Flash Address を `0x0` にし、`imadoko-cardputer-v1.0.0.bin` を選んで「Program」を押します。
   4. 終わったら USB を抜き、SD カードを挿して電源を入れます。

   コマンドで書くなら `esptool --chip esp32s3 write_flash 0x0 imadoko-cardputer-v1.0.0.bin` です。
   元のファームウェアには、M5Burner で書き戻せます。
   [Launcher](https://github.com/bmorcelli/Launcher) を使っているなら、同じ `.bin` を SD カードに置いて Launcher から入れることもできます。

### POTA のリスト

POTA のリストは再配布の条件が書かれていないため、配布物に入っていません。
Windows 版を一度ネットにつないで起動すると `%APPDATA%\imadoko-locator` に `pota.bin` ができるので、SD カードの `imadoko` フォルダーへコピーしてください。
同じ場所の `sota.bin` もコピーすると、`spots.bin` より優先して使います。
`pota.bin` がなくても、区域のわかる国立公園などは表示できます。

## 使い方

電源を入れ、空の見える場所に置きます。画面は 4 つあり、右上の四角がいまの画面を示します。

| キー | 働き |
| --- | --- |
| 1〜4、Tab、←→、G0 ボタン | 画面の切り替え（1 現在地、2 周辺、3 災危通報、4 受信機と設定） |
| ↑↓、Enter | 一覧で選ぶ、詳しく見る |
| ` （Esc）、BackSpace | 戻る |
| R | 周辺の範囲（5・10・20・50 km） |
| P、S | POTA、SOTA を一覧に出すか |
| B、C | 明るさ、白黒の反転（屋外では白地が見やすい） |
| V | 通知の音量（切るときは「なし」） |
| T | 音のテスト |
| E | 現在地が対象外の災危通報も通知するか |
| D | SD カードの `.nmea` を順に再生し、最後に受信機へ戻る |
| H | 使い方 |

矢印は、キーの右下にある `;` `.` `,` `/` です。Fn は要りません。

- 受信機がなくても、D キーで石鎚山の記録や災危通報の訓練を試せます。画面には「再生中」と出ます。
- 5 秒以上測位できないと、最後の場所を薄い色で残します。
- 方位は **真北** 基準です。POTA と SOTA の判定の決まりと注意は [Windows 版](windows.md#使い方)と同じです。
- 周辺の一覧は、POTA と SOTA それぞれ近い順に 50 件までです。
- 設定は本体に保存します。災危通報の対象を判定するため、最後に測位した場所も本体に保存します。

### 災危通報

[Windows 版](windows.md#災危通報みちびき-l1s)と同じ決まりで、現在地に関係する緊急と警報を画面と音で知らせます。
どれかのキーを押すと閉じます。地図は出ません。
受信機から日付が届くまでの通報は、いつのものか決められないため表示しません。

M5Stack の GNSS 付き Cap や GPS ユニットの受信チップ（AT6668）は、ファームウェアが **V6.3.8.0 以上** なら L1S を受信できます。
版は 4 の画面の「災危通報」の横に出ます。V6.3.2.0 では受信できないことが報告されています。
受信の設定はこのソフトが接続のたびに行い、受信機には保存しません。J アラートなど（DCX）を受信できた報告は、まだありません。
更新の方法は次にあります。**失敗すると GNSS が使えなくなるおそれがあります。** Cap LoRa-1262 は M5Stack のガイドの対象機器に入っていません。

- [M5Stack の AT6668 更新ガイド](https://docs.m5stack.com/ja/guide/common/at6668_internal_fw_upgrade)
- [Cap LoRa-1262 を Cardputer ADV につけたまま更新する、有志のキット](https://github.com/mohawkpunks/cap-lora1262-gnss-update)（テスト版）

設定の命令は [L1S-SPEC](https://github.com/qpsk1234/firmware/blob/l1s-develop/docs/L1S-SPEC.md) によります。

遅れや受信漏れもあるため、避難の判断をこの機器だけに頼らないでください。

## うまく動かないとき

- 「SD カードを読めません」：FAT32 か、`imadoko` フォルダーが一番上にあるかを確かめてください。カードは電源を入れたまま挿し直せます。
- 「受信機を探しています」のまま：4 の画面に、調べているポートと速度が順に出ます。一巡に 20 秒ほどかかります。
- 音が出ない：V を押すと、選んだ音量で 2 回鳴ります。イヤホンを挿していると、本体のスピーカーは鳴りません。
  鳴らなければ T を押してください。3 通りの方法で順に鳴らすので、聞こえた番号を押すと、次からその方法を使います。
  4 の画面の「音の回路」が × なら、音声出力か音声チップが正しく応答していません。
- 災危通報が出ない：4 の画面の「災危通報」が「受信機が古い」なら、GNSS のファームウェアが古く、L1S を受信できません（[災危通報](#災危通報)）。
  「待機中」なら設定は済んでいます。南の空が見える屋外で待ってください。動きは D キーの訓練の記録で試せます。
- 測位しない：屋外で数分待ってください。4 の画面に衛星の数が出ます。

## ビルド

[PlatformIO](https://platformio.org/) を使います。

```sh
pip install platformio
pio run -d apps/cardputer                 # .pio/build/cardputer/firmware.factory.bin（0x0 に書く）
pio run -d apps/cardputer -t upload       # 書き込みまで行う
```

配布用の ZIP は次で作ります。POTA を含む `spots.bin` は受け付けません。

```sh
python3 tools/release/pack_cardputer.py --data out/ --out dist/
```

画面は PC でも描けます（SDL2 と M5GFX が必要）。記録を最後まで再生し、各画面を PPM で保存します。

```sh
cmake -B build -DIMDK_M5GFX=apps/cardputer/.pio/libdeps/cardputer/M5GFX && cmake --build build
mkdir -p shots && build/ui_shots out/ samples/ishizuchi.nmea shots
```

## しくみ

- 判定と通報の解読は、Windows 版・Android 版と同じ共通コア（`core/`）です。
- `muni.bin`（約 10 MB）はメモリーに載らないため、4 KB ずつ読んで最近の分だけを残します（`cached_source.h`）。1 回の判定で読むのは数百 KB です。
- 受信（`receiver.cpp`）、判定（`places.cpp`）、画面とキー（`ui.cpp`、`main.cpp`）は別々に動き、判定中も画面は止まりません。
- 受信機の信号線を探すあいだは、こちらからは何も送りません。受信できてから、Grove の u-blox にだけ L1S の設定を送ります（電源を切ると元に戻ります）。
