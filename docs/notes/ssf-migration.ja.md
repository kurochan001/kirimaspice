# SSF 出力の削除と移行手順

[English](ssf-migration.md) · [結果を保存する](../USER_MANUAL.ja.md#結果を保存する) · [HDF5 出力仕様](hdf5-output.ja.md)

**v0.0.5 から v0.0.6 への移行**　v0.0.6 で SSF 出力を廃止しました。
公開済みの v0.0.5 や保存済みのファイルは変更しません。HDF5 を有効にしなくても移行できます。

## 利用者の手順

| 目的 | v0.0.6 での指定 |
|---|---|
| 動作点、DC 掃引、AC、過渡、周期定常、ノイズを保存 | `--raw-binary-out waves.raw` |
| テキストで波形を確認 | `--raw-out waves.raw` |
| AC、ひずみ、モンテカルロの CSV や Touchstone に基底名を指定 | `-o waves` |
| 波形と CSV の両方が必要 | `--raw-binary-out waves.raw -o waves` |

以前の `-o waves.ssf` は波形を保存しません。`-o` は最後の拡張子を除いたパスを派生ファイルの基底名に使います。
raw を指定せずに `-o` で `.ssf` を指定した場合は警告が出ます。旧ファイルの残存を今回の出力と取り違えないでください。

```sh
# 過渡波形
build/kirimaspice --raw-binary-out waves.raw examples/rc_step.sp
# AC の複素数値を ac.raw に保存し、waves_ac.csv も出力
build/kirimaspice -o waves --raw-out ac.raw examples/rc_lowpass_ac.sp
```

旧 SSF では −50 pA が 0 A に丸められ、1 ns 未満の時刻の区別も失われることがあります。
保存済みデータは残してください。精度が必要なときは当時のネットリスト、モデル、設定で再実行し、別名の raw を保存します。
拡張子の変更で形式は変換できません。SSF 読み込みや自動変換は提供しません。

## 移行時の確認事項

1. **本体**　SSF ライター、公開ヘッダ、ビルド対象、専用テスト、Zstandard 依存を同時に外しました。
   C++ から `SSFWriter` を使っていた場合は `RawBinaryWriter` の API に合わせて呼び出しを変更します。
   `.SAVE` の選択、`.STEP` と `.TEMP` の出力、複数解析、WAV、制御モードの検査は残しています。
2. **拡張機能**　現行の kirimasim-vscode が渡す `--raw-binary-out=waves.raw -o waves.ssf` は
   v0.0.6 でも `waves.raw` と必要な `waves_ac.csv` などを生成します。表示は raw を使用します。
   旧版をサポートする間は、この引数を維持できます。旧版に `-o waves` を渡すと `waves` という SSF を
   書くことがあるため、引数の整理は対応バージョンと過去の実行記録の検証方法を確認してから行います。
3. **リリース前**　上記2例、旧引数と既存ファイルの保護、信号の絞り込み、降順と入れ子の DC、
   温度とパラメーターの掃引、制御実行の停止と再開を確認します。ヘルプと日英の文書を確認し、ローカル CI と
   GitHub CI の結果を記録します。必要なら公開済みの v0.0.5 を使って旧動作を再現できます。
4. **任意の HDF5 出力**　長い波形の保管には [HDF5](hdf5-output.ja.md) も使えます。実行中の表示にはバイナリ raw を使います。
