# JLOG への運用地の送信

Windows 版は、「JLOG へ送る」に印を付けると、いまの運用地（JCC / JCG、POTA、SOTA、グリッドロケーター）を
同じ PC のログソフト [JLOG](https://github.com/Nao700/JLOG) へ送ります。JLOG の受け口は、JLOG のリポジトリで開発中です。
別の機器の JLOG へは、同じ電文を [lan-link.md](lan-link.md) の方法で送ります。

電文は共通コアの `place_message`（[operating_place.h](../core/include/imdk/operating_place.h)）が作ります。
JLOG を止めて `python tools/jlog/listen.py` を動かすと、送っている内容を見られます。

## 通信の仕様（プロトコル 1）

| 項目 | 内容 |
| --- | --- |
| 方式 | UDP。1 データグラムに 1 通。返事は不要 |
| 宛先 | 127.0.0.1、ポート 17390 |
| 形式 | ADIF の ADI 形式で 1 レコード。文字コードは UTF-8、長さは UTF-8 のバイト数 |
| 大きさ | ふだん 150〜600 バイト |
| 間隔 | 内容が変わったらすぐ（約 1 秒以内）。変わらなくても約 5 秒ごと |
| 起動の順番 | どちらが先でもよい。JLOG が起動していなくても、送る側はエラーにしない |

ポート番号は仮の値です。送る側は `settings.ini` の `jlog_port` で変えられます。

### 項目

値がない項目は送りません。知らない項目は無視してください。

| 項目 | 内容 | 例 |
| --- | --- | --- |
| `PROGRAMID`（ヘッダー） | 送り手の名前 | `IMADOKO` |
| `APP_IMADOKO_PROTOCOL` | この仕様の版 | `1` |
| `APP_IMADOKO_STATE` | 状態（次の表） | `LIVE` |
| `APP_IMADOKO_TIME` | 測位した時刻（UTC）。受信機から日付が届くまでは付かない | `20261222T020236Z` |
| `MY_GRIDSQUARE` | グリッドロケーター 6 桁 | `PM63ns` |
| `MY_DXCC`、`MY_COUNTRY` | 国 | `339`、`Japan` |
| `MY_STATE` | 都道府県番号 2 桁（JCC / JCG の先頭 2 桁と同じ） | `38` |
| `MY_CNTY` | JCC は 4 桁、JCG は 5 桁、区は 6 桁 | `3806` |
| `APP_IMADOKO_CNTY_KIND` | `JCC` か `JCG`。区は `JCC` | `JCC` |
| `MY_CITY_INTL` | 都道府県名と市区町村名 | `愛媛県西条市` |
| `MY_POTA_REF` | 公園番号。複数ならコンマ区切り | `JP-0146` |
| `APP_IMADOKO_POTA_NAME` | 公園名。複数なら「、」区切り | `石鎚国定公園` |
| `MY_SOTA_REF` | 山頂番号 1 つ | `JA5/EH-001` |
| `APP_IMADOKO_SOTA_NAME` | 山の名前 | `Ishiduchisan (Tengudake)` |
| `APP_IMADOKO_CHECK` | 推定なので本人の確認が要るもの。`CNTY`、`POTA`、`SOTA` のコンマ区切り | `SOTA` |

`APP_IMADOKO_CHECK` に入る条件は次のとおりです。

- `CNTY`：市区町村の境界の外にいて、300 m 以内で最も近い市区町村を選んだ（海岸など）。
- `POTA`：公園の区域データがなく代表点から 500 m 以内で推定した、または区域がデータの作成後に変わっている公園を含む。
- `SOTA`：山頂から水平 200 m 以内で推定した。標高差は見ていないため、`MY_SOTA_REF` があれば必ず付く。

### 状態

| `STATE` | 意味 | JLOG の扱い |
| --- | --- | --- |
| `LIVE` | いま測位できている | 運用地として使う |
| `LAST` | 測位が途切れた。中身は最後の場所 | 使う。「最終測位 時刻」と表示する |
| `WAIT` | まだ測位していない。場所の項目はない | 使わない |
| `TEST` | 記録ファイルの再生。本当の現在地ではない | 「テスト」と表示し、**交信には保存しない** |
| `OFF` | 送信をやめた、または終了した | 運用地を消す |

知らない状態は `WAIT` と同じに扱ってください。`APP_IMADOKO_PROTOCOL` が `1` でないときは使わず、「対応していない版です」と表示してください。

### 実際の例

ヘッダーのあとに改行が 1 つあり、レコードは 1 行です。

```
imadoko-locator <ADIF_VER:5>3.1.7 <PROGRAMID:7>IMADOKO <PROGRAMVERSION:5>0.6.0 <EOH>
<APP_IMADOKO_PROTOCOL:1>1 <APP_IMADOKO_STATE:4>LIVE <APP_IMADOKO_TIME:16>20261222T020236Z <MY_GRIDSQUARE:6>PM63ns <MY_DXCC:3>339 <MY_COUNTRY:5>Japan <MY_STATE:2>38 <MY_CNTY:4>3806 <APP_IMADOKO_CNTY_KIND:3>JCC <MY_CITY_INTL:18>愛媛県西条市 <MY_POTA_REF:7>JP-0146 <APP_IMADOKO_POTA_NAME:18>石鎚国定公園 <MY_SOTA_REF:10>JA5/EH-001 <APP_IMADOKO_SOTA_NAME:24>Ishiduchisan (Tengudake) <APP_IMADOKO_CHECK:4>SOTA <EOR>
```
