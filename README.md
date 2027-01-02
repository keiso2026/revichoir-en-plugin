# ReviChoir EN

フォルマント・グレイン合成による英語合唱／歌唱音源（VSTi）です。
日本語版ReviChoirの姉妹機で、フィルターで母音を作るのではなく、
フォルマントそのものを短い粒（グレイン）としてピッチ周期ごとに
発生させる古典方式3種（FOF／VOSIM／PAF）をエンジン切替で搭載
しています。録音素材は使っていません。英語はアメリカ英語
（rを発音する形）を基準にしています。

- エンジン3種：FOF（減衰正弦波グレイン）／VOSIM（sin²パルス列）／
  PAF（波形整形＋位相整列キャリア）
- リリックモード：歌詞欄に英文を打ち、メロディのノート
  1つごとに次の音節を歌います。ルールは1行＝1小節です
  （v1.4.0）。小節をまたぐ歌詞は、またぐ分も同じ行に書いて
  次の行を空行にしてください。その空行の小節で余りの音節を
  歌います。歌詞のある行の小節頭では必ずその行の先頭音節
  から歌い始め、前の行の余りは捨てます。空行で余りもない
  小節はメリスマ（まだ何も歌っていない場合は無音）です。
  DAWの1小節目が歌詞の1行目（Start barで変更可）。単語は
  そのまま書けます。複数音節の単語は
  次のノートが次の音節、300msを超える間が空いたら次の
  単語へ進みます。和音は同じ音節を一緒に歌います。
  小節の途中から再生開始（シーク・ループ折り返し含む）した
  場合は、その小節の残りは無音で、次の小節頭から歌い
  始めます。以前の歌詞に入っている「|」は空白として
  読み飛ばされるので、そのまま使えます
- 発音辞書（v1.7.0）：CMU Pronouncing Dictionary
  （CMUdict、121,727語）を内蔵しています。出典は
  https://raw.githubusercontent.com/cmusphinx/cmudict/master/cmudict.dict
  （2027-01-01取得）で、ライセンスはBSD 2-clauseです
  （著作権表示・免責文はCMUDICT-LICENSE.txtに同梱）。
  複数発音のある単語は最初の発音を使います（readは/red/）。
  強勢は音量に反映されます（主強勢0dB、副強勢-3dB、
  無強勢-5.5dB。弱音節の母音はシュワ寄りに寄ります）。Amazing Grace 1番の22語は従来の発音を
  優先します（the/aの弱形など）。辞書にない単語は赤字で
  表示され「la」で代用発音します
- ハイフン手動分割（v1.6.0）：辞書にある単語をハイフンで
  割ると、割った数だけノートに割り当てられます。
  graceやsweetのような1音節語も「gra-ce」「swee-t」と
  書けば語尾子音を別の音符でタイミングできます
  （/ɡreɪ/＋/s/）。断片数＝音節数なら各断片＝各音節
  （a-ma-zing）。断片数が音節数より多いと最後の音節から
  さらに割ります（a-ma-zi-ng）。断片数が音節数より
  少ない場合はハイフンを無視して自然な音節数で歌います
  （a-mazingは3ノート）。結合形が辞書にないハイフン語は
  従来どおり別単語として扱います（grace-how）
- かな入力（v1.2.0）：歌詞欄にひらがな／カタカナでも書けます。
  1モーラ＝1音節でノートに順に割り当て、英単語と混在も
  できます（例：1行目「ドレミ」、2行目は空行、3行目
  「ファソ」）。拗音は1モーラ、促音「っ」・撥音「ん」・
  長音「ー」はノートを消費しません。再生位置の確認に
  使えます
- 行番号ガター（v1.2.1）：歌詞欄の左端に
  行番号が出ます（Start bar＋行位置＝その行の小節番号で、
  初期歌詞では1, 2, 3, …）。行ごとに1ずつ増え、空行も
  1行として数えます。Start barを変えると即時追従します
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
- 画面は左右レイアウト（v1.5.0、940×560）：左半分が
  プリセット選択と歌詞欄（幅438×高さ288、約13行）、
  右半分がエンジン切替とノブの常時表示です。ノブは
  VOICE／ARTICULATION／ENSEMBLE／VIBRATOの4つの枠に
  分かれ、各枠の主なノブが大きく表示されます。
  Outputは右下に大きく表示されます
- ポルタメント（v1.8.0）：エンジン切替の右のPortamentoを
  ONにすると、前の音符を保持したまま次の音符を重ねて
  入力したときに音程が滑らかに移動します（音節は通常
  どおり発音します）。滑る時間は後の音のベロシティで
  決まり、高いほど速く（vel 127で約30ms）、低いほど
  ゆっくり（vel 64で約120ms、vel 1で約300ms）なります。
  このときベロシティは時間だけに使い、音量は前の音から
  引き継ぎます。OFFは従来どおりのクロスフェードです。
  重なっていない音符では滑りません。起動時はONです
- モノフォニック（v1.8.0）：MonoをONにすると同時に鳴る
  音程は1つだけになり、後から入った音符が優先します。
  現在の音を離すと、まだ押さえている前の音へ戻ります
  （音節は進みません）。OFFは従来どおり和音が鳴ります。
  起動時はONです。Mono＋Portamentoで単旋律を重ねて弾くと、
  ベロシティで滑る速さをコントロールできます
- 自動コーダ分割（v1.9.0）：歌詞欄下のAuto SplitをONに
  すると、sweetやsoundのように語尾が破裂音や子音の塊で
  終わる単語は、歌詞にハイフンを入れなくても母音と
  語尾子音の2音符に分かれて歌います（メロディは
  sweeとtの2音符を打ち込んでください）。amazingや
  graceのように伸ばせる子音で終わる単語は分かれません
  （分けたいときはgra-ceのようにハイフンを入れて
  ください）。OFFは従来どおりの割り当てです。起動時は
  ONです。サンプル曲はOFF前提で作ってあるため、再生
  するときはAuto SplitをOFFにしてください
- Portamento／Mono／Auto Splitはプリセットとは独立で、
  プリセットを切り替えても変わりません（v1.10.0）。
  起動時は3つともONです
- 歌詞欄の右端の数字は、その行（小節）に必要なノート数
  です（v1.10.0）。Auto SplitのON/OFFで変わる行は現在の
  設定に応じた数になります。空行（持ち越し小節）は
  「-」と表示されます
- 英語のなまり感軽減（v1.11.0）：弱い音節（the、a、
  amazingの両端など）は小さく曖昧な母音で歌い、強い
  音節との対比が付きます。語尾子音の断片（swee-tのt等）
  は「トゥ／ドゥ」にならず子音で終わります。断片の
  ノートのベロシティを下げると断片自体が小さくなります
  （ポルタメント中でも効きます）。how／like／grace等の
  二重母音は2つの母音に分かれず滑らかに移ります。
  かな入力は従来どおりです
- 楽器プラグインのためONチェックボックス／バイパス／Mixはありません
- ファクトリープリセット14種、ユーザープリセット保存／削除
  （「User: 名前」表示）、A/B比較（A→Bコピー付き、DAWプロジェクト
  に保存）、プリセット変更表示「 *」
- サンプル曲（examples/、v1.7.0で5曲追加し計6曲）：
  各曲にメロディMIDIと歌詞テキスト（.txt）があります。
  使い方は、MIDIをDAWに読み込み、歌詞テキストを
  プラグインのOpen...で読み込み、Auto SplitをOFFにし
  （起動時はONです。サンプルはOFF前提です）、Start bar 1
  のまま1小節目から再生してください。全曲Cメジャー、曲頭は
  1小節目＝歌詞1行目です。編曲はいずれも自前の単旋律のみで、
  既存の楽譜・MIDIは使っていません。
  - Amazing Grace（90BPM、3/4）：作詞John Newton
    （1725-1807、1779年発表）、曲は1829年初出の
    アメリカ民謡。デフォルト歌詞のままでも歌います
  - Ode to Joy / Joyful, Joyful, We Adore Thee
    （歓喜の歌、100BPM、4/4）：曲はBeethoven
    （1770-1827、交響曲第9番1824年初演）、英語の歌詞は
    Henry van Dyke（1852-1933、1907年作詞・1911年発表）
  - Twinkle Twinkle Little Star（100BPM、4/4）：
    作詞Jane Taylor（1783-1824、1806年発表）、曲は
    フランス民謡（1761年初出）
  - Oh! Susanna（112BPM、4/4）：作詞・作曲
    Stephen Foster（1826-1864、1848年発表）。
    歌詞は現代の浄化版の1番＋サビのみを使っています
  - Silent Night（60BPM、3/4）：作曲Franz Xaver Gruber
    （1787-1863、1818年作曲）、原詞Joseph Mohr
    （1792-1848、1816年作詞）、英訳John Freeman Young
    （1820-1885、1859年発表）
  - Jingle Bells（120BPM、4/4、サビ）：作詞・作曲
    James Lord Pierpont（1822-1893、1857年発表）
  - 歌い回し（v1.8.0で作り直し）：英語の歌い方に寄せて
    音符の長さを整形しています。graceやsweetのように
    語尾子音（コーダ）のある音節は、次の音符の約0.16秒
    手前で音符を終えてコーダに余裕を持たせ、長い単語は
    gra-ce、swee-tのようにハイフン分割してコーダの
    タイミングを前に置いています。コーダのない音節は
    次の音符へ約0.07秒（約50〜70tick）重ならせて滑らかに
    つなぎ、フレーズの切れ目では約0.30秒早く終えて
    ブレスの間を開けています。自分でメロディを入れる
    ときも、滑らかにつなぎたい場所は音符を少し重ならせ、
    コーダを聞かせたい場所は少し手前で音符を切ると
    自然になります

Formats: VST3 / AU / Standalone (JUCE 8.0.10).
Minimum macOS: Intel 10.13 or later / Apple Silicon 11 or later
(deployment target 10.13, verified with vtool after a Mac build).

Status: v1.10.0 Mac build succeeded (GitHub Actions
run #14, artifact ReviChoirEN-macOS-v1.10.0). v1.11.0
reduces the Japanese-accented (katakana-English) feel:
unstressed syllables are quieter and schwa-like, coda
fragments end on the consonant (their note velocity now
sets their volume even under portamento), and diphthongs
glide continuously; verified on Linux locally, waiting
for ご主人様's separate GitHub upload / Mac build
instruction.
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
| 33 | Portamento | off / on |
| 34 | Mono | off / on |
| 35 | Auto Split | off / on |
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
   - `examples/` フォルダ（サンプル曲6曲のメロディMIDIと
     歌詞テキスト。MIDIをDAWへ読み込み、歌詞テキストを
     プラグインのOpen...で読み込んで、Start bar 1のまま
     1小節目から再生してください）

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
   - 左右レイアウト（歌詞欄の折り返し・追従、ノブの枠分け）とエンジン3種（FOF／VOSIM／PAF）の
     聴き比べ
   - 和音で同じ音節を一緒に歌うこと
   - プリセット切替、A/B比較、ユーザープリセットの保存／削除
   - Outputの音量感（プリセット切替でOutputが変わらないこと）

## Changelog

### v1.7.1

- Fixed voices piling up the longer the plugin sang: a
  single melody gradually sounded thicker and louder
  (measured on a provided song: active voices rose to the
  16-voice cap and RMS roughly doubled over one chorus;
  PANIC reset it). Syllable articulation only released
  the previous voices when the held-note list was
  non-empty, so a voice whose held-list entry had already
  been removed (for example a short note queued behind
  the previous syllable's coda) kept sustaining forever.
  The release is now unconditional, and starting a voice
  also releases any same-pitch voice still marked held.

### v1.7.0

- CMUdict pronunciation dictionary embedded (121,727
  words, BSD 2-clause, licence file included), hyphen
  syllable splitting (gra-ce), and five more sample
  songs with melody MIDI and lyrics text files.


### v1.5.0

- GUI layout refresh (940x560, left/right): lyrics side on
  the left (preset, lyrics editor 438x288 with the
  bar-number gutter, Start bar / After lyrics, lyrics
  file buttons, current syllable display), engine buttons
  and knobs always visible on the right, grouped in four
  category frames (VOICE / ARTICULATION / ENSEMBLE /
  VIBRATO) with each frame's main knob larger. The Sound
  panel is gone. Parameters, state format, DSP and lyrics
  handling are unchanged.

### v1.4.1

- Fixed the first note staying silent when playback
  started with the playhead exactly on a bar head
  (starting off the bar head sounded), and the same
  happening at every lyric line's bar head during
  playback (the line then started on the next note).
  The first block's
  reported position can sit a hair before the bar head,
  or the bar-head note can sit inside a block that starts
  just before it; both filed the note under the previous
  bar. A position within 0.1 beat before a bar head now
  counts as a bar-head start, and a note's bar is judged
  from its own position (block position plus its offset
  inside the block, converted at the host tempo).

### v1.4.0

- Lyrics rule simplified (ご主人様's proposal): one text
  line = one bar. A lyric crossing a bar line is written
  whole on its line with the next line left empty; that
  empty line's bar sings the leftover syllables. At a
  lyric line's bar head singing always restarts at that
  line's first syllable (leftovers discarded). An empty
  line with no leftover melismas (silent before anything
  has sung). Trailing empty lines are carry-over bars; a
  single trailing newline is only a terminator. The old
  "|" marker is retired and read as whitespace, so older
  lyrics keep singing line by line. Default lyrics
  rewritten to match (empty line after "amazing").
- Starting playback mid-bar (including seek and loop
  fold-back) now stays silent for the rest of that bar
  and starts singing at the next bar head, instead of
  singing that bar's line from its head and shifting
  every following syllable. Starting at a bar head with
  the first note later in the bar (a pickup) still sings
  immediately; the decision uses the transport position
  when the sync was flagged, with 0.1 beat tolerance.
  A note held across the bar head does not start singing
  until re-struck.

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
  Extra notes inside a line still melisma until the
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
  by one per line. Playback follow uses one line per bar
  from the start bar.

### v1.1.0

- Simple lyrics mode trial: keyswitch phoneme input retired.
  Type English lyrics (plain words, no hyphen splitting) and
  each melody note sings the next syllable. DAW bar 1 =
  first line by default (Start bar adjustable);
  discontinuous transport jumps re-sync to the current
  bar's line. A gap over 300 ms skips to the next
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
