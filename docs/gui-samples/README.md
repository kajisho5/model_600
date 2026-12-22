# GUI サンプル（全画面）

GUI v3「流れ」（`docs/design/v3/DESIGN_V3.md`）の Qt コードを、そのままオフスクリーン描画した画像です。帯と数値は、5 つのユニットの DSP エンジンに 26 秒間の合成音声を流して得た値です。

再生成コマンド：

```bash
cmake -S . -B build -DMODEL600_BUILD_GUI_SAMPLES=ON
cmake --build build --target m600_render_gui_samples
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=2 ./build/m600_render_gui_samples docs/gui-samples
```

| # | 画面 | 内容 |
|---|---|---|
| 01 | ![](01_console_unit01_ja.png) | ボーカル |
| 02 | ![](02_console_unit01_en.png) | 同・英語 |
| 03 | ![](03_console_unit01_states.png) | 音楽を間違って入れたときの警告と、アップデートの案内 |
| 04 | ![](04_console_unit02_collab.png) | 通話 |
| 05 | ![](05_console_unit03_game.png) | ゲーム |
| 06 | ![](06_console_unit04_bgm.png) | BGM |
| 07 | ![](07_console_director_ja.png) | 配信全体 |
| 08 | ![](08_console_director_en.png) | 同・英語 |
| 09 | ![](09_mini_unit01.png) | 小さい表示（ボーカル） |
| 10 | ![](10_mini_director.png) | 小さい表示（配信全体） |
| 11 | ![](11_calibration_measuring.png) | 10秒で自動調整：測定中 |
| 12 | ![](12_calibration_success.png) | 調整できたとき |
| 13 | ![](13_calibration_clip_warning.png) | 声が割れているとき |
| 14 | ![](14_calibration_no_voice.png) | 声が聞こえないとき |
| 15 | ![](15_obs_filter_panel_approx.png) | OBS のフィルタ設定画面（**近似の再現**。実物は OBS が描画） |
| 16 | ![](16_console_unit01_too_loud.png) | 声が大きすぎるとき |
| 17 | ![](17_console_unit01_no_sound.png) | マイクの音が来ないとき |
| 18 | ![](18_console_unit02_en.png) | 通話・英語 |
| 19 | ![](19_console_unit03_en.png) | ゲーム・英語 |
| 20 | ![](20_console_unit04_en.png) | BGM・英語 |
| 21 | ![](21_console_director_trouble.png) | 配信全体：BGM がつながっていない、音が大きすぎる、左右が逆 |
| 22 | ![](22_console_unit04_singing.png) | BGM：「歌うとき」をオンにした状態 |
| 23 | ![](23_mini_too_loud.png) | 小さい表示：声が大きすぎるとき |

右クリックメニューに、言語、常に手前に表示、コンパクト表示、初期設定に戻す、自動測定、アップデート、認証の解除があります。
