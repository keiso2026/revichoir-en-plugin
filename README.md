# ReviChoir EN

フォルマント・グレイン合成による英語合唱／歌唱音源（VSTi）です。
日本語版ReviChoirの姉妹機で、フィルターで母音を作るのではなく、
フォルマントそのものを短い粒（グレイン）としてピッチ周期ごとに
発生させる古典方式3種（FOF／VOSIM／PAF）をエンジン切替で搭載
しています。録音素材は使っていません。英語はアメリカ英語
（rを発音する形）を基準にしています。

- エンジン3種：FOF（減衰正弦波グレイン）／VOSIM（sin²パルス列）／
  PAF（波形整形＋位相整列キャリア）。同じ母音表・同じ操作系で
  聴き比べできます
- 英語の音素セレクト操作：ノート48以上が音程、24〜47が子音
  24種（p b t d k g f v th dh s z sh zh h ch j m n ng l r w y）、
  12〜23が母音12種、11がクリア、10が息（ささやき）です
- 音程ノートの前に置いた子音は語頭（オンセット）の待ち行列に
  入ります（最大3個、str-等のクラスタは約180msに圧縮）。
  母音が鳴っている間に置いた子音は語末（コーダ）としてその場で
  鳴り（最大3個、-kst等）、y／wは二重母音の滑りになります
  （my = ah＋y滑り、now = ah＋w滑り、joy = aw＋y滑り）
- 和音対応：無音からの最初の音だけが語頭子音を担当し、追加音は
  母音から参加します（合唱）。音程16音×アンサンブル最大4声
- 楽器プラグインのためONチェックボックス／バイパス／Mixはありません
- ファクトリープリセット14種、ユーザープリセット保存／削除
  （「User: 名前」表示）、A/B比較（A→Bコピー付き、DAWプロジェクト
  に保存）、プリセット変更表示「 *」
- 同梱例MIDI（examples/）：Amazing Grace（1番、Cメジャー。
  作詞は1779年、曲は1829年初出のアメリカ民謡で、どちらも
  著作権切れ）、音素チャート、最小対。メロディとセレクタは
  別トラック・同一チャンネル、曲はファイル上5小節目から
  始まります

Formats: VST3 / AU / Standalone (JUCE 8.0.10).
Minimum macOS: Intel 10.13 or later / Apple Silicon 11 or later
(deployment target 10.13, verified with vtool after a Mac build).

Status: v1.0.0 source implemented and verified on Linux
(DSP tests, UI capture, listening WAVs). Mac build waits for
ご主人様's separate instruction. See SPEC.md and PROGRESS.md.

## MIDI CC

CC1 = vibrato depth (added), CC11 = expression (volume),
CC74 = Formant. The following also write their parameter
directly (the GUI knob follows, and the preset name gains
" *" like any other edit). The full CC range maps linearly
onto the full parameter range.

| CC | Parameter | Range |
|---|---|---|
| 20 | Bandwidth | 50-200 % |
| 21 | Grain | 0-100 |
| 22 | Brightness | 0-100 |
| 23 | Breath | 0-100 % |
| 24 | Consonant Level | -24..+12 dB |
| 25 | Consonant Time | 50-200 % |
| 26 | Glide | 0-300 ms |
| 27 | Detune | 0-30 cents |
| 28 | Width | 0-100 |
| 29 | Vibrato Rate | 3-8 Hz |
| 30 | Vel Sens | 0-100 |
| 31 | Coda Level | -24..+12 dB |
| 32 | Diphthong | 0-100 |
| 74 | Formant | -50..+50 % |

Engine and Voices are fixed when a note starts, so they have
no CC assignment (use a preset / program change instead).
Program change: PC0-13 = factory presets, PC14+ = user presets.

## 手順

### 1. Actions でビルドを実行する

- ファイルをアップロード（main ブランチへの push）すると自動でビルドが始まります
- 手動実行は、リポジトリの **Actions** タブ →「Build macOS plugin」→「Run workflow」

### 2. 成果物をダウンロードする

1. Actions タブで完了した実行（run）を開きます
2. ページ下部の **Artifacts** から `ReviChoirEN-macOS` をダウンロードします（要GitHubログイン）
3. zip を展開すると、中に次の2つが入っています
   - `ReviChoir EN.vst3`
   - `ReviChoir EN.component`

### 3. Mac にインストールする

| ファイル | コピー先 |
|---|---|
| `ReviChoir EN.vst3` | `~/Library/Audio/Plug-Ins/VST3/` |
| `ReviChoir EN.component` | `~/Library/Audio/Plug-Ins/Components/` |

すでに古い版が入っている場合は、先に古い版を削除してからコピーしてください。

### 4. 隔離属性を外す（未署名ビルドのため必要）

そのままコピー＆ペーストで使えます。

```sh
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/"ReviChoir EN.vst3"
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/"ReviChoir EN.component"
```


#### 毎回コマンドを入力しなくて済む方法（Automator のフォルダアクション）

一度設定しておくと、プラグインをコピー先フォルダへ入れた時点で隔離属性が自動で外れるので、上のコマンドを毎回入力しなくて済みます。

1. Automator を起動し、新規書類で「フォルダアクション」を選びます
2. 画面上部で、対象フォルダに `~/Library/Audio/Plug-Ins/VST3` を指定します
3. 左側のライブラリから「シェルスクリプトを実行」を右側へドラッグします
4. シェルは `/bin/bash`、**入力の引き渡し方法は「引数として」に変更**します（「stdinへ」のままだとファイル名が渡らず、動きません）
5. スクリプト欄に次を貼り付けます

```sh
for f in "$@"
do
    case "$f" in
        *.vst3|*.component)
            xattr -dr com.apple.quarantine "$f"
            ;;
    esac
done
```

6. 名前を付けて保存します（例：`VST3検疫解除`）
7. AU（`.component`）も使う場合は、対象フォルダを `~/Library/Audio/Plug-Ins/Components` にした同じフォルダアクションをもう1つ作ります

注意：このフォルダへ入れた `.vst3` / `.component` は、出所を問わず自動で隔離属性が外れます。自分でビルドしたものや、信頼できる入手先のものだけを入れてください。DAW で認識されないときは、上のコマンドを手動で実行してください。

### 5. DAW で確認する

1. Studio One などの DAW を起動します（起動時にスキャンされます）。すでに起動していた場合はプラグインの再スキャンを実行してください
2. 楽器（インストゥルメント）一覧に **ReviChoir EN**（keiso 製）が表示されれば成功です
3. 確認ポイント：
   - ノート48以上で音が鳴り、子音・母音セレクタで発音が
     切り替わること（GUIの音節表示も追従すること）
   - 語頭クラスタ（str-等）と語末子音（-ng、-kst等）、
     y／w滑りの二重母音
   - エンジン3種（FOF／VOSIM／PAF）の聴き比べ
   - 和音で語頭子音が最初の音だけに付くこと
   - プリセット切替、A/B比較、ユーザープリセットの保存／削除
   - Outputの音量感（プリセット切替でOutputが変わらないこと）

## Changelog

### v1.0.0

- First release. English sister instrument of the Japanese
  formant-grain choir: three engines (FOF / VOSIM / PAF),
  24 consonants + 12 vowels, onset clusters (max 3, compressed
  to about 180 ms), word-final codas triggered during the vowel
  (max 3, extension capped at about 400 ms), y/w diphthong
  glides, dark l and r-colouring, polyphonic choir
  (16 notes x up to 4 ensemble voices), 14 factory presets.

## Licence

AGPLv3. See LICENSE.
