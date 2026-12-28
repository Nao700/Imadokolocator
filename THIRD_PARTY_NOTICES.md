# 第三者のソフトウェアに由来する部分

`core/src/l1s_tables.cpp`（災危通報の地域名や警報名などの表）は、[azarashi](https://github.com/nbtk/azarashi) 0.17.1 の
コード表から `tools/data/build_l1s_tables.py` で作成しました。`core/src/l1s.cpp` の文面も azarashi に合わせています。
azarashi のライセンスは次のとおりです。

```
MIT License

Copyright (c) 2022 NBTK

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

# 災危通報の地図

`data/l1s_map.bin` と `core/src/l1s_areas.cpp` は、次のデータを加工して作成しました（座標の簡略化、市区町村との対応づけ）。

- 気象庁「予報区等GISデータ」（<https://www.data.jma.go.jp/developer/gis.html>）。
  簡略化と GeoJSON 化は [Ichihai1415/JMA-GIS-GeoJSON](https://github.com/Ichihai1415/JMA-GIS-GeoJSON)（[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/deed.ja)）
- 市区町村の範囲：「国土数値情報（行政区域データ）」（国土交通省、CC BY 4.0）
- 火山の位置：気象庁「日本活火山総覧（第4版）」とその追補
- 外国の陸地：Natural Earth（パブリックドメイン）

# 配布する実行ファイルに入るライブラリ

- Windows 版を MinGW-w64 で作ると、GCC のランタイム（GPL-3.0、GCC Runtime Library Exception）と
  MinGW-w64 のランタイム（winpthreads を含む）が実行ファイルに入ります。MinGW-w64 のライセンスの全文は、
  ZIP の `licenses/mingw-w64.txt` にあります。
- Android 版の APK には、Kotlin 標準ライブラリ（[Apache License 2.0](https://www.apache.org/licenses/LICENSE-2.0)、JetBrains s.r.o. と貢献者）と、
  LLVM の libc++（Apache License 2.0 with LLVM Exceptions）が入ります。
- Cardputer 版のファームウェアには、次のものが入ります。全文は `apps/cardputer/licenses`（ZIP では `licenses`）にあります。
  M5GFX・M5Unified・M5Cardputer（MIT License、M5Stack）、LovyanGFX（FreeBSD License、lovyan03 ほか）、
  日本語フォントの efont（3-clause BSD License、/efont/ The Electronic Font Open Laboratory）、
  キーボードの読み取りに使う Adafruit TCA8418（BSD License、Adafruit Industries）、
  [Arduino core for the ESP32](https://github.com/espressif/arduino-esp32)（LGPL-2.1）、
  [ESP-IDF](https://github.com/espressif/esp-idf)（Apache License 2.0、Espressif Systems。FreeRTOS などを含む）。
  このリポジトリのソースコードと `docs/cardputer.md` の手順で、ライブラリを差し替えて作り直せます。

# 市区町村、公園、山頂のデータ

- 市区町村と自然公園の区域：「国土数値情報（行政区域データ、自然公園地域データ）」（国土交通省）を加工して作成
  （[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/deed.ja)。自然公園の岡山県分は非商用に限る）
- 山頂：[Summits on the Air](https://www.sota.org.uk/) の公式リストから、日本周辺の分を変換。SOTA の名称とロゴは同プログラムの商標です。
- 公園：配布物には入っていません。アプリが [Parks on the Air](https://pota.app/) の公式リストを取得します。
- JCC / JCG の番号：日本アマチュア無線連盟（JARL）が定めた番号を、市区町村のコードに対応づけた独自の表です。

このソフトは、POTA、SOTA、JARL の公式のものではありません。
