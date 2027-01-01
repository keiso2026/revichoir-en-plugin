# ReviChoir EN

フォルマント・グレイン合成による英語合唱／歌唱音源（VSTi）です。
日本語版ReviChoirの姉妹機で、フィルターで母音を作るのではなく、
フォルマントそのものを短い粒（グレイン）としてピッチ周期ごとに
発生させる古典方式3種（FOF／VOSIM／PAF）をエンジン切替で搭載
しています。録音素材は使っていません。英語はアメリカ英語
（rを発音する形）を基準にしています。

- エンジン3種：FOF（減衰正弦波グレイン）／VOSIM（sin²パルス列）／
  PAF（波形整形＋位相整列キャリア）
- リリックモード（v1.1.0）：歌詞欄に英文を打ち、メロディの
  ノート1つごとに次の音節を歌います。音節は小節を跨いで
  持ち越します。「|」は強制的に位置をリセットしたいときに
  入れる任意の記号で、必ず入れる必要はありません。入れた
  区間は順に小節に対応し小節頭で位置を合わせます
  （「||」は2小節分。単語はそのまま書き、ハイフン分割は
  不要です）。入れなくても行番号と再生追従は行単位で
  進みます。DAWの1小節目が歌詞の最初の区間／行
  （Start barで変更可）。複数音節の単語は次の
  ノートが次の音節、300msを超える間が空いたら次の単語へ
  進みます。和音は同じ音節を一緒に歌います
- 発音辞書は試作としてAmazing Grace 1番の単語のみ内蔵。
  辞書にない単語は赤字で表示され「la」で代用発音します
- かな入力（v1.2.0）：歌詞欄にひらがな／カタカナでも書けます。
  1モーラ＝1音節でノートに順に割り当て、英単語と混在も
  できます（例：「ドレミ | ファソ |」）。拗音は1モーラ、
  促音「っ」・撥音「ん」・長音「ー」はノートを消費しません。
  再生位置（小節同期・持ち越し・「|」区間）の確認に使えます
- 行番号ガター（v1.2.1、v1.2.3で表示調整）：歌詞欄の左端に
  行番号が出ます（Start bar＋行位置で、初期歌詞では
  1, 2, 3, …）。「|」の有無にかかわらず行ごとに1ずつ
  増え、空行も1行として数えます。Start barを変えると
  即時追従します
- 歌詞の保存（v1.2.3、v1.3.0で真因修正）：歌詞欄と
  Start bar（とAfter lyrics）の編集はホストへ状態変更と
  して通知され、プロジェクト保存で最後の状態がそのまま
  復元されます。v1.2.3までは保存・再読込を繰り返すと
  古い歌詞が重複して残り、最初の断片に戻る不具合が
  ありました
- 再生追従（v1.2.2、v1.3.0で修正）：再生中、現在歌って
  いる行が表示範囲外に出たら歌詞欄が自動でスクロールして
  追いかけます（現在行の行番号はアクセント色で強調）。
  歌詞欄をクリックしただけでは止まらず、実際に文字を
  変更した直後とIME変換中だけ止まります。手でスクロール
  して先を見ている間は引き戻さず、次の行で再開します
- After lyrics（v1.3.0）：歌詞が尽きた後のノートの動作を
  「After lyrics:」で選べます。Loop（最初の歌詞へ戻る）／
  Silence（無音）／La la la（毎ノート「ら」、既定）／
  Do re mi（ドレミファソラシを循環）。歌詞の行数を超えて
  再生しても現在行表示は最終行で止まります（Loopでも表示は
  戻らず、発音だけ最初へ戻ります）
- 歌詞ファイル（v1.3.0）：歌詞欄下のSave／Reload／
  Open...で歌詞をテキストファイル（UTF-8）として保存・
  再読み込みできます。テキストエディタで編集してReload
  する使い方もできます。DAWのソングファイルの場所は
  プラグインから知る手段がないため、同じフォルダへの
  自動保存はできず、初回にSaveで場所を選ぶ形です
  （選んだパスはプロジェクトに覚えます）
- 音色はプリセット選択中心で、エンジンとノブは「Sound」
  パネルに隠れています（既定は閉）。Outputは右下常時表示
- 楽器プラグインのためONチェックボックス／バイパス／Mixはありません
- ファクトリープリセット14種、ユーザープリセット保存／削除
  （「User: 名前」表示）、A/B比較（A→Bコピー付き、DAWプロジェクト
  に保存）、プリセット変更表示「 *」
- 同梱例MIDI（examples/）：Amazing Graceメロディのみ
  （1番、Cメジャー、90BPM、3/4、1小節目開始。作詞は1779年、
  曲は1829年初出のアメリカ民謡で、どちらも著作権切れ）。
  デフォルト歌詞のままDAWで再生するとそのまま歌います

Formats: VST3 / AU / Standalone (JUCE 8.0.10).
Minimum macOS: Intel 10.13 or later / Apple Silicon 11 or later
(deployment target 10.13, verified with vtool after a Mac build).

Status: v1.2.3 (lyrics save fix + line-number gutter)
Mac build succeeded (GitHub Actions run #5, artifact
ReviChoirEN-macOS). v1.3.0 fixes playback follow stopping
partway (focus alone no longer pauses it, the current line
no longer wraps past the end of the lyrics, visibility is
re-checked every tick) and adds the After lyrics option
(Loop / Silence / La la la / Do re mi, default La la la);
verified on Linux locally, waiting for ご主人様's separate
GitHub upload / Mac build instruction.
See SPEC.md and PROGRESS.md.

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
3. zip を展開すると、中に次のものが入っています
   - `ReviChoir EN.vst3`
   - `ReviChoir EN.component`
   - `examples/` フォルダ（サンプルMIDI：Amazing Grace
     メロディのみ、1小節目開始。DAWへ読み込んで、デフォルト
     歌詞のまま再生するとそのまま歌います）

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
   - 例MIDIを読み込んで1小節目から再生し、歌詞欄の行と
     小節が合ってAmazing Graceを歌うこと
   - 現在の行・単語表示が追従すること、辞書にない単語が
     赤字で出ること
   - Soundパネルの開閉とエンジン3種（FOF／VOSIM／PAF）の
     聴き比べ
   - 和音で同じ音節を一緒に歌うこと
   - プリセット切替、A/B比較、ユーザープリセットの保存／削除
   - Outputの音量感（プリセット切替でOutputが変わらないこと）

## Changelog

### v1.3.0

- Fix lyrics reverting after reopening a song (the real
  cause, still present in v1.2.3): restored LyricsState /
  ABState children were left inside the APVTS tree, so each
  save duplicated them and restore read the oldest copy.
  Both sides now strip those children, duplicated states
  from older versions recover the newest copy, and an
  editor left open across a state restore no longer
  overwrites restored lyrics with its stale text.
- Playback follow no longer stops partway: clicking into
  the lyrics field (keyboard focus) does not pause it any
  more - only an actual text edit (2.5 s) or IME composition
  does. Visibility of the current line is re-checked every
  timer tick instead of only when the line changes, and a
  manual scroll holds follow off only until the next line.
- Lyrics text file buttons (Save / Reload / Open...):
  save the lyrics as a UTF-8 text file, edit it in a text
  editor, and Reload it. The plugin cannot know where the
  DAW song file lives (no such VST3/AU API), so Save asks
  for a location the first time and remembers the path in
  the project afterwards.
- New "After lyrics" option for notes past the end of the
  lyrics: Loop (wrap to the first lyric, the old
  behaviour), Silence, La la la (default), or Do re mi
  (do re mi fa so la shi cycling). Saved with the project
  as non-parameter state; older projects read as La la la.
  Extra notes inside a "|" section still melisma until the
  bar head in every mode. Past the last line, the current
  line display stays on the last line in every mode, Loop
  included (only the singing wraps).

### v1.2.3

- Fix lyrics (and Start bar) not being saved with the
  project: they are non-parameter state, and edits now
  notify the host (nonParameterStateChanged) so it
  re-saves the current text; the editor text is also
  flushed into the processor right before serialising.
- Gutter numbers are Start bar + line index, increasing
  by one per line whether or not the line has "|"
  ("|" is an optional forced-reset marker). Playback
  follow also works without "|": one line per bar from
  the start bar. With "|", section sync takes precedence.

### v1.1.0

- Simple lyrics mode trial: keyswitch phoneme input retired.
  Type English lyrics (plain words, no hyphen splitting) and
  each melody note sings the next syllable; syllables carry
  over bar lines as one stream. "|" marks a bar line: sections
  map to successive bars and re-align at each bar head
  ("||" = a two-bar section, e.g. a word carried over the
  bar line). DAW bar 1 = first section by default (Start bar
  adjustable); discontinuous transport jumps re-sync to the
  current bar's section. A gap over 300 ms skips to the next
  word; chords share one syllable. Built-in dictionary covers
  only the Amazing Grace verse-1 words for now (unknown words
  sing "la" and are listed in red). Sound shaping is
  preset-first with engine/knobs hidden in a closed-by-default
  Sound panel. Includes v1.0.1 below.

### v1.0.1

- Consonant clarity revision after a blind listening check:
  fricative noise bands separated (s high, sh low, th/dh
  exaggerated), longer closures and affricate frication,
  audible word-final stop bursts, nasal place cues (m/n/ng),
  lower r F3 against clear l, and cluster segment floors so
  str-/spr- keep every consonant inside the 180 ms onset.
  No parameter, preset or vowel-table changes.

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
