# EZDJ（JUCE 版）

マッシュアップ制作用の 2 デッキ DJ ソフトを、JUCE（C++）で作り直したもの。
同じリポジトリのルートにある Electron 版の機能を段階的に移していく。

## 進み具合

| 段階 | 内容 | 状態 |
| --- | --- | --- |
| 1 | 2 デッキ再生、ドラッグ＆ドロップ、波形、CUE、ミキサー（EQ・フェーダー・クロスフェーダー）、オーディオ設定（WASAPI / ASIO） | 実装済み |
| 2 | Rubber Band で音程とテンポを別々に変える、BPM固定 / SYNC、キーSYNC | 未着手 |
| 3 | キー・BPM 解析（テンポマップ・キーマップ）と手動編集 | 未着手 |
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
- キーボード: Space で A、Enter で B の再生/停止
- ミキサー: 3 バンド EQ（左端でキル）、チャンネルフェーダー、クロスフェーダー（中央で両方 100%）、マスター
- スライダーはダブルクリックで初期値に戻る
- 「オーディオ設定」で出力デバイス・サンプルレート・バッファサイズを選択（次回起動時も復元）
- 起動引数で曲を渡すと A → B の順に読み込む: `EZDJ.exe 曲A.wav 曲B.mp3`
  - 動作確認用: `EZDJ.exe 曲A.wav 曲B.wav --selftest report.txt 3` で、両デッキを 3 秒再生して状態を report.txt に書き出し終了する

## ライセンスについての注意

JUCE は AGPLv3 または商用ライセンス、第 2 段階で使う予定の Rubber Band は GPL または商用ライセンス。
個人で使う分には問題ないが、配布・販売する場合は条件を確認すること。
