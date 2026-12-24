# WSJT-X への現在地の送信

Windows 版は、同じ PC の WSJT-X へグリッドロケーターを送れます。使い方は [windows.md](windows.md) にあります。

## 電文

WSJT-X の UDP プロトコル（WSJT-X のソースの `Network/NetworkMessage.hpp`）の Location です。数値はビッグエンディアンです。

| 内容 | 型 | 値 |
| --- | --- | --- |
| マジックナンバー | quint32 | `0xadbccbda` |
| スキーマ番号 | quint32 | 2 |
| 種類 | quint32 | 11（Location） |
| 相手の Id | utf8（quint32 の長さ＋本体） | `WSJT-X` |
| グリッドロケーター | utf8 | `PM63ns` など 6 桁 |

- スキーマ番号は、WSJT-X が最初に使う 2 にします。WSJT-X は届いた番号が自分より大きいと、以後の送信をその番号に上げるためです。
- WSJT-X 2.7.0 と 3.0.2 は Id を見ません。`--rig-name` を付けて複数を起動していると、そのすべてに届きます。
- WSJT-X が使うのは、Accept UDP requests と AutoGrid の両方がオンのときだけです。

## 送り先のポート

WSJT-X は「UDP Server」（初期値 127.0.0.1:2237）へ送る側で、要求は自分の送信元ポートで受けます。このポートは起動のたびに変わります。
2237 で待ち受ければ分かりますが、そのポートは JLOG や JTAlert などのログソフトが使っていることがあります。

そこで 2237 は開かず、`wsjtx.exe` が開いている IPv4 の UDP ポートを Windows に問い合わせ（`GetExtendedUdpTable`）、127.0.0.1 からそこへ送ります。
UDP Server がマルチキャストでも同じです。

- UDP Server を IPv6 のアドレス（`::1` など）にしていると見つかりません。
- 別の PC の WSJT-X へは送れません。

## 送る時機

- グリッドが変わったとき。境目での行き来を防ぐため、0.0005 度（約 50 m）入ってから変えます。
- WSJT-X が起動したとき（2 秒ごとに探します）。
- そのほかは 30 秒ごと。起動の途中で取りこぼしたときや、AutoGrid を後からオンにしたときのためです。

## 設定の確認

WSJT-X は電文を捨てても何も返しません。そこで `%LOCALAPPDATA%\WSJT-X\WSJT-X.ini` の `[Configuration]` にある
`AutoGrid` と `AcceptUDPRequests` を読み、`false` なら画面で知らせます。読むだけで、書き換えません。

## JTDX

JTDX のソースでは種類 11 が予約だけで、処理がありません（2026-12-23 に確認）。

## 受信の確認

`tools/wsjtx/listen.py` が WSJT-X の代わりになります。`python.exe` を同じフォルダーに `wsjtx.exe` という名前でコピーし、それで実行してください。
