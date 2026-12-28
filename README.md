# いまどこロケーター（Imadokolocator）

アマチュア無線の移動運用向けに、GNSS で測った現在地から
「いま、どこにいるのか」を無線家の言葉で教えてくれるソフトウェアです。

## ダウンロード

[Releases](https://github.com/Nao700/Imadokolocator/releases) から入手できます。

- **Windows 版**：ZIP を展開し、同梱の「はじめにお読みください.txt」に沿って起動してください。
- **Android 版**：APK を端末で開いてインストールしてください。
- **Cardputer 版**：ZIP を展開し、同梱の「はじめにお読みください.txt」に沿って、本体への書き込みと SD カードの準備をしてください。

## できること

- GNSS センサーで現在地を測定する
- 現在地の **市区町村名** を表示する
- 現在地の **グリッドロケーター**（6 桁）を表示する
- 現在地の **JCC / JCG ナンバー** を表示する
- 現在地の **POTA**（Parks on the Air）の公園番号と、**SOTA**（Summits on the Air）の山岳番号を表示する
- 周辺の POTA / SOTA スポットまでの **方位と距離** を表示する
- QZSS みちびきの **L1S 災危通報** を受信できる受信機では、緊急地震速報・津波・火山などの警報のうち、現在地に関係するものを通知し、対象の地域を地図に表示する
  - 災危通報に対応していない受信機では、この機能は使わず無視します

すべての判定は **オフライン** で行います。電波の届かない山頂や公園でも動くよう、必要なデータはすべて端末内に持ちます。
インターネットを使うのは、POTA と SOTA の公式リストを取得するときだけです（初回に自動、あとはボタンで更新）。

## 対応環境と検証の順序

| 順序 | 環境 | GNSS 受信機 |
| --- | --- | --- |
| 1 | Windows | 市販の受信機（USB / シリアル、NMEA 出力） |
| 2 | Android | 端末内蔵の GNSS |
| 3 | ESP32 搭載ガジェット | M5Stack 製品（例：Cardputer ADV ＋ GNSS） |
| 4 | Linux | 市販の受信機（USB / シリアル、NMEA 出力） |

## 開発計画

1. **オフライン用データの下ごしらえ**
   市区町村の境界と JCC / JCG の対応表、POTA の公園リスト、SOTA の山頂リストを公開ソースから集め、
   ライセンスを確認したうえで、ESP32 でも扱える小さな形式に変換する。
2. **共通コアの実装**
   C / C++ で、NMEA の読み取り、市区町村名と JCC / JCG の判定、周辺の POTA / SOTA までの方位と距離の計算を作り、
   座標を入れると正しい番号が返ることをテストで確かめる。
3. **Windows 版 → Android 版**
   市販の GNSS 受信機で Windows 版を動かし、次に端末内蔵 GNSS を使う Android 版を作る。
   災危通報は L1S に対応した受信機でのみ有効にする。
4. **ESP32 版 → Linux 版**
   M5Stack 製品で ESP32 版を検証し、最後に Linux 版を仕上げる。

進み具合：1 と 2 は完了、3 は Windows 版が完成し（災危通報を含む。測位と受信は実機で確認済み）、Android 版も実機で動作を確認しました。
4 は、M5Stack Cardputer ADV 用の Cardputer 版ができました（Cardputer ADV の実機で、GNSS 付きの Cap での測位と表示を確認済み）。
使い方とビルド方法は [docs/windows.md](docs/windows.md)、[docs/android.md](docs/android.md)、[docs/cardputer.md](docs/cardputer.md) を参照してください。

## リポジトリの構成

```
docs/data-sources.md   使用するデータの出典とライセンス
docs/data-format.md    端末内データ（.bin）の形式
data/                  JCC / JCG 対応表などの入力データと、災危通報の地図
docs/windows.md        Windows 版の使い方とビルド方法
docs/android.md        Android 版の使い方とビルド方法
docs/cardputer.md      Cardputer 版（ESP32）の使い方とビルド方法
docs/jlog-link.md      ログソフト JLOG へ運用地を送る電文
docs/lan-link.md       LAN の別の機器の JLOG へ送る方法
docs/wsjtx-link.md     WSJT-X へグリッドロケーターを送る方法
core/                  共通コア（C++17。判定、方位と距離、NMEA、災危通報、運用地の送信）
apps/windows/          Windows 版
apps/android/          Android 版（Kotlin）
apps/cardputer/        Cardputer 版（ESP32、PlatformIO）
tools/data/            データ変換ツール（Python）
tools/cli/             共通コアを使うコマンド（imdk_lookup、imdk_l1s、imdk_spots）
tools/jlog/            JLOG の代わりに電文を受けるスクリプトと、LAN で見本を送るスクリプト
tools/wsjtx/           WSJT-X の代わりにグリッドロケーターを受けるスクリプト
tools/release/         Windows 版と Cardputer 版の配布用 ZIP を作るスクリプト
samples/               動作確認用の NMEA 記録
tests/                 変換ツールと共通コアのテスト
THIRD_PARTY_NOTICES.md 災危通報のコード表と地図、実行ファイルに入るライブラリの出典とライセンス
```

## オフライン用データの作り方

データの入手方法は [docs/data-sources.md](docs/data-sources.md) を参照してください。
入手したファイルを `raw/` に置いてから、次のように変換します。
N03 は、ダウンロードした都道府県別の ZIP をそのまま何個でも渡せます。

```sh
python3 tools/data/build_data.py \
  --n03 raw/n03/*.zip \
  --sota raw/summitslist.csv \
  --a10 raw/a10/*.zip \
  --out out/
```

`out/` に `muni.bin`（市区町村と JCC / JCG）、`spots.bin`（SOTA）、`parks.bin`（自然公園の区域）ができます。
全国分で `muni.bin` が約 10.6 MB、`spots.bin` が約 0.42 MB（SOTA 9,537 座）、`parks.bin` が約 1.6 MB（395 公園）です（2026-12-21 時点のデータ）。
POTA の公園リストは入りません。アプリが初回に公式サイトから取得します（2,884 か所）。
`--pref 東京都` のように都道府県を絞ると、さらに小さくできます。
変換結果は次のコマンドで確かめられます。

```sh
python3 tools/data/lookup.py --data out/ 35.6812 139.7671
```

テストの実行：

```sh
python3 -m unittest discover -s tests          # 変換ツール
cmake -B build && cmake --build build          # 共通コア
ctest --test-dir build --output-on-failure
```

災危通報の解読は、[azarashi](https://github.com/nbtk/azarashi) の結果を保存した `tests/fixtures/l1s_reference.txt` と比べます。
無作為な通報で直接比べる方法は `tests/core/l1s_reference.py` の冒頭にあります。

共通コアのテストでは、同じ座標に対する C++ と `tools/data/lookup.py` の答えが一致することも確かめます。
変換した全国データで比べるには、次のようにします。

```sh
python3 tests/core/compare_with_python.py build/imdk_lookup --data out/ --points 1000
```

## ライセンス

ソースコードは [MIT License](LICENSE) です。
地図や山頂などのデータと、ほかのソフトウェアに由来する部分には、それぞれの条件があります（例：自然公園の岡山県分は非商用に限る）。
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) と [docs/data-sources.md](docs/data-sources.md) を確かめてください。
