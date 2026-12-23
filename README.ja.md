# X3Dctl

[English](README.md) | **日本語** | [プロジェクトサイト（日本語）](https://unixcraft-studios.github.io/X3Dctl/ja/)

X3Dctl は、Linux 上の AMD Ryzen プロセッサ向けの軽量なコマンドラインユーティリティです。CPU トポロジーに基づいたワークロード配置、システム全体の動作方針、スケジューリングポリシーを明示的に制御します。

常駐デーモンやバックグラウンドでのポーリングは行いません。設定はコマンド実行時に適用されます。

## 主な機能

- AMD X3D ドライバーが利用可能な場合の動作モード切り替え。
- 対応する Ryzen マルチ CCD 構成でのプロセス配置。
- システムの動作方針に応じた GPU IRQ アフィニティの制御。
- L3 キャッシュ共有ドメイン、CPPC 優先コア順位、配置先の確認。

システム全体の動作方針とプロセスポリシーは独立しています。配置先を判定できない場合は、プロセスが継承した CPU アフィニティを維持します。不正なトポロジーに依存する操作は拒否されます。

## インストール

Arch Linux (AUR):

```sh
yay -S x3dctl
```

ソースからビルド（リポジトリのルートディレクトリで実行）:

```sh
make
sudo make install
```

ビルドには GCC、Make、libcap の開発用ファイルが必要です。詳細は [動作要件（英語）](README.md#requirements) を参照してください。

## 基本コマンド

| コマンド | 説明 |
| --- | --- |
| `x3dctl status` | CPU トポロジー、X3D モード、GPU IRQ などの状態を表示 |
| `x3dctl gaming` | ゲーミング向けのシステム動作方針を選択 |
| `x3dctl performance` | パフォーマンス向けのシステム動作方針を選択 |
| `x3dctl run <command...>` | アプリケーションに組み込みプロファイルを適用して起動 |
| `man x3dctl` | マニュアルを表示 |

アプリケーションと組み込みプロファイルの関連付けは `/etc/x3dctl.conf` で行います。

```ini
steam=gaming
blender=frequency
obs=workstation
```

## 詳細情報

本ページは日本語の概要です。コマンドの詳細、ハードウェア対応範囲、権限、制限事項については、英語版の [README](README.md) と `man x3dctl` を参照してください。
