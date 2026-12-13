# EZDJ（JUCE 版）

マッシュアップ制作用の 2 デッキ DJ ソフトを、JUCE（C++）で作り直したもの。
同じリポジトリのルートにある Electron 版の機能を段階的に移していく。

## 進み具合

| 段階 | 内容 | 状態 |
| --- | --- | --- |
| 1 | 2 デッキ再生、ドラッグ＆ドロップ、波形、CUE、ミキサー（EQ・フェーダー・クロスフェーダー）、オーディオ設定（WASAPI / ASIO） | 実装済み |
| 2 | Rubber Band で音程とテンポを別々に変える、SYNC、キーを合わせる / キーSYNC、ナッジ（キー・BPM は手動入力） | 実装済み |
| 3 | キー・BPM の自動検出（テンポマップ・キーマップ）と手動編集、BPM固定 | 未着手 |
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
  - 「元のキー」を選ぶ（自動検出は第 3 段階）
  - ピッチ ±12 半音
  - 「キーを合わせる」: もう片方と同じキー（メジャー/マイナーが違えば平行調）に最小の移調で合わせる
  - 「キーSYNC」: もう片方のキーに合わせ続ける（相手のピッチを変えても追従）
- **BPM**（キーは変わらない）
  - 「元のBPM」を入力、または TAP（4 回以上）。倍テン/半テンは ½ / ×2
  - テンポ ±50%。再生 BPM を直接入力しても OK
  - 「SYNC」: もう片方の BPM に合わせ続ける（倍テン/半テンは変化の小さい方）。解除しても今のテンポを保つ
- 上部に両デッキのキーの相性（Camelot）と BPM の差を表示
- キーボード: Space で A、Enter で B の再生/停止
- ミキサー: 3 バンド EQ（左端でキル）、チャンネルフェーダー、クロスフェーダー（中央で両方 100%）、マスター
- スライダーはダブルクリックで初期値に戻る
- 「オーディオ設定」で出力デバイス・サンプルレート・バッファサイズを選択（次回起動時も復元）
- 起動引数で曲を渡すと A → B の順に読み込む: `EZDJ.exe 曲A.wav 曲B.mp3`
  - 動作確認用: `EZDJ.exe 曲A.wav 曲B.wav --selftest report.txt 3` で、両デッキを 3 秒再生して状態を report.txt に書き出し終了する
    （`--bpm-a 128 --key-a 9m --bpm-b 97 --key-b 4 --sync-b --keysync-b` のようにキー・BPM・SYNC も指定できる。キーは 0=C〜11=B、末尾 m でマイナー）
  - 動作確認用: `EZDJ.exe --render 入力 出力.wav 秒数 テンポ倍率 移調半音` で、1 曲をテンポ・移調付きで WAV に書き出す

## ライセンスについての注意

- JUCE: AGPLv3 または商用ライセンス
- [Rubber Band Library](https://breakfastquay.com/rubberband/)（v4.0.0、ビルド時に取得）: GPL v2 以降 または商用ライセンス
- ASIO SDK（使う場合）: Steinberg ASIO License または GPLv3

個人で使う分には問題ないが、配布する場合は GPL 系（ソース公開）で配布するか、各ライブラリの商用ライセンスを取得すること。
