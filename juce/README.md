# EZDJ（JUCE 版）

マッシュアップ制作用の 2 デッキ DJ ソフトを、JUCE（C++）で作り直したもの。
同じリポジトリのルートにある Electron 版の機能を段階的に移していく。

## 進み具合

| 段階 | 内容 | 状態 |
| --- | --- | --- |
| 1 | 2 デッキ再生、ドラッグ＆ドロップ、波形、CUE、ミキサー（EQ・フェーダー・クロスフェーダー）、オーディオ設定（WASAPI / ASIO） | 実装済み |
| 2 | Rubber Band で音程とテンポを別々に変える、SYNC、キーを合わせる / キーSYNC、ナッジ（キー・BPM は手動入力） | 実装済み |
| 3 | キー・BPM の自動検出（テンポマップ・キーマップ）と手動編集、BPM固定、区間の変わり目での SYNC / キーSYNC の追従 | 実装済み |
| 4 | VST3 プラグイン、WAV 書き出し | 未着手 |

## ビルドに必要なもの

- Visual Studio 2026（または Build Tools 2026）の「C++ によるデスクトップ開発」（CMake ツールを含む）
- Git（JUCE を取得するため）

```powershell
winget install --id Microsoft.VisualStudio.BuildTools --override "--passive --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
```

## ビルド

「Developer PowerShell for VS 2026」で、この `juce` フォルダに移動して:

```powershell
cmake -B build -A x64
cmake --build build --config Release
```

実行ファイルは `build\EZDJ_artefacts\Release\EZDJ.exe`。初回は JUCE をダウンロードするので時間がかかる。

### ASIO を使う場合

Steinberg の ASIO SDK（[公式サイト](https://www.steinberg.net/developers/)）を展開し、そのフォルダを指定する。

```powershell
cmake -B build -A x64 -DEZDJ_ASIO_SDK_DIR="C:/Users/dream/Documents/ASIOSDK"
```

ASIO が無くても、「オーディオ設定」で **Windows Audio (Exclusive Mode)** を選べば低遅延で鳴らせる。

## 操作

- 曲ファイルをデッキ A / B にドラッグ＆ドロップ（「開く」ボタンも可）。WAV / AIFF / FLAC / OGG / MP3 / WMA、
  Windows 標準の Media Foundation 経由で M4A（AAC / ALAC。iTunes で買った曲など）/ AAC / MP4 / MOV の音声
  - コピー防止（DRM）付きの `.m4p`（2009 年以前の iTunes Store の曲、Apple Music のダウンロード）は読めない
- 全体波形をクリック・ドラッグでシーク、拡大波形をドラッグで細かく位置合わせ
- CUE: 停止中は現在位置をキューに設定、再生中はキューへ戻って停止
- ナッジ ◀◀ ▶▶: 押している間だけ ±4% で拍の位置合わせ
- **KEY**（テンポは変わらない）
  - 読み込むと自動検出（Electron 版と同じ方式を C++ に移植）。**転調も検出**し、拍の位置で区切った「キーマップ」を作る
  - 間違っていたら「元のキー」（再生中の区間）や「候補」ボタン、キーマップの表で直す。「手動 ↺」で自動検出の結果に戻る
  - キーマップの「＋ 再生位置で区切る」で転調位置を追加。開始時刻（1:23.45 形式）の修正、× で削除
  - ピッチ ±12 半音
  - 「キーを合わせる」: もう片方と同じキー（メジャー/マイナーが違えば平行調）に最小の移調で合わせる
  - 「キーSYNC」: もう片方のキーに合わせ続ける。**どちらかが転調しても、変わり目で移調量を自動で切り替える**
- **BPM**（キーは変わらない）
  - 読み込むと自動検出。**途中のテンポ変化も検出**し、小節で区切った「テンポマップ」を作る
  - 「元のBPM」（再生中の区間）を入力、または TAP（4 回以上）。倍テン/半テンは ½ / ×2（全区間）。「手動 ↺」で自動に戻る
  - テンポマップの表で区間ごとに開始時刻・BPM・**拍子（2/4〜7/4）**を編集。「＋ 再生位置で区切る」「ここを1拍目に」
  - テンポ ±50%。再生 BPM を直接入力しても OK
  - 「BPM固定」: 曲の途中でテンポが変わっても、常に同じ BPM で再生する
  - 「SYNC」: もう片方の今の BPM に合わせ続ける（倍テン/半テンは変化の小さい方）。**どちらかのテンポが変わっても変わり目で追従**。解除すると今の BPM で固定
- 波形に拍・小節線、テンポの変わり目（黄）、転調（紫）を表示。表の番号をクリックするとその区間の頭へ移動
- 上部に両デッキのキーの相性（Camelot）と BPM の差を表示
- キーボード: Space で A、Enter で B の再生/停止
- ミキサー: 3 バンド EQ（左端でキル）、チャンネルフェーダー、クロスフェーダー（中央で両方 100%）、マスター
- スライダーはダブルクリックで初期値に戻る
- 「オーディオ設定」で出力デバイス・サンプルレート・バッファサイズを選択（次回起動時も復元）
- 起動引数で曲を渡すと A → B の順に読み込む: `EZDJ.exe 曲A.wav 曲B.mp3`
  - 動作確認用: `EZDJ.exe 曲A.wav 曲B.wav --selftest report.txt 3` で、両デッキを 3 秒再生して状態を report.txt に書き出し終了する
    （`--bpm-a 128 --key-a 9m --lock-b 120 --seek-b 36 --sync-b --keysync-b` のように指定できる。キーは 0=C〜11=B、末尾 m でマイナー）
  - 動作確認用: `EZDJ.exe --render 入力 出力.wav 秒数 テンポ倍率 移調半音 [lock=BPM] [keyto=9m]` で、1 曲を WAV に書き出す
  - 動作確認用: `EZDJ.exe --analyze 入力 レポート.txt` で、キーマップ・テンポマップの検出結果を書き出す

## ライセンスについての注意

- JUCE: AGPLv3 または商用ライセンス
- [Rubber Band Library](https://breakfastquay.com/rubberband/)（v4.0.0、ビルド時に取得）: GPL v2 以降 または商用ライセンス
- ASIO SDK（使う場合）: Steinberg ASIO License または GPLv3

個人で使う分には問題ないが、配布する場合は GPL 系（ソース公開）で配布するか、各ライブラリの商用ライセンスを取得すること。
