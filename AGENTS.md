# model_600 — 作業の決まり

## Mac 版の配布（署名・公証）— 仕組みは用意済み。自前で作らない

Mac 向けの配布物は **Developer ID 署名 ＋ Apple の公証（notarization）** を通した `.dmg` にする。仕組みは `kajisho5/runway` に用意してあり、このリポはそれを呼ぶだけ。

- `.github/workflows/release-mac.yml` → `kajisho5/runway/.github/workflows/mac-notarize.yml@main` を呼ぶ
- 流れ：`build` を実行 → `products` に当たったバンドルを内側から順に Developer ID で署名（hardened runtime ＋ timestamp）→ `.dmg` 化 → `notarytool` で公証 → ステープル → Artifacts に `MODEL600-<version>.dmg`
- 証明書と API キーは runway / hanger 側の Secrets にある。**このリポに証明書・鍵・`.p8`・パスワードを置かない。CMake や Xcode 側で配布用の署名設定もしない**（JUCE の ad-hoc 署名はそのままでよい。runway が `--force` で署名し直す）
- 通し確認の記録は `docs/RUNWAY_CHANGES.md`

### コードを書いたら必ずやること

1. `release-mac.yml` の `build` と `products` を実際のビルド構成に合わせる
   - 今の構成：OBS プラグイン（CMake ＋ Qt6 ＋ OBS 31.1.1 SDK）、Universal（`arm64;x86_64`）、macOS 12.0 以上
   - `build: bash tools/ci/build_macos_release.sh` → 成果物は `dist-mac/model600.plugin`（Pro 版。音声モデルと THIRD_PARTY_NOTICES.md を Contents/Resources に同梱）と `dist-mac/MODEL 600 Installer.app`（プラグインを OBS のプラグインフォルダへコピーするアプリ。`packaging/macos/installer/`）
   - dmg の窓（背景・アイコン位置・ボリュームアイコン）は `packaging/macos/dmg/settings.py`（dmgbuild）。設計は `docs/design/dmg/DMG_DESIGN.md`。runway の `dmg_settings` 入力に渡すと dmgbuild で窓のレイアウト付きの dmg になる（渡さなければ `hdiutil` で窓の設定なし）
   - ビルドを変えたら `build.yml` の `macos-release` ジョブ（同じスクリプトを Xcode 26 で実行）が通ることを確認する
   - `products` は glob（`**` 可）。1 行でも当たらないとエラーで止まる
2. hardened runtime で動くようにする。マイク入力を使う Standalone などで entitlements が要る場合は、リポに `.entitlements` を置き、`release-mac.yml` に `entitlements: <パス>` を足す
3. dmg に同梱するインストール説明が要るなら、テキストを置いて `readme: <パス>` を足す

### 実行のしかた

- **このリポの Actions → release-mac → Run workflow** で実行する（iPhone の GitHub アプリからも可）。公証済みの `MODEL600-<バージョン>.dmg` は、実行結果の Artifacts「MODEL600-notarized」に出る。手動実行のときのバージョンは短いコミット ID になる
- ビルドの条件（`build`・`products`・`readme`・`dmg_settings`）は `release-mac.yml` に書いてある。変えるときはそちらを直す
- runway 側の **mac-release** からも同じものを作れる（予備。入力の例は `docs/RUNWAY_CHANGES.md`）
- タグ（`v1.0.0` など）を push しても実行され、dmg 名にバージョンが入る
- 必要な Secrets（`ASC_KEY_ID` / `ASC_ISSUER_ID` / `ASC_KEY_P8_BASE64` / `APPLE_TEAM_ID` / `MATCH_GIT_TOKEN`）は runway の sync-secrets が配布済み。このリポで手動登録・変更しない
- このリポは public なので Actions の macOS ランナーは無料

### 対象外

- AAX（Pro Tools）：PACE の署名が別途必要なので、この仕組みでは扱わない
- Windows 版（VST3）のコード署名：未対応
- App Store / TestFlight：Mac 版プラグインは Developer ID 配布なので使わない
