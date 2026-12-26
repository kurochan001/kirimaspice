# 参照データ

[English](README.md) · 英語版が正で、食い違うときは英語版に従います。

ここと `tests/validation/` には、テストが比べる ngspice の結果があります。どのファイルにも、それを作る
デッキを一緒に置いています。`tools/check_references.py` は、入っている ngspice でデッキを一時ディレクトリで
実行し、結果を比べます。

```sh
python3 tools/check_references.py               # 1 つ目の表のすべてのファイル
python3 tools/check_references.py rlc_resonance # パスにこの文字列を含むデッキ
python3 tools/check_references.py --write NAME  # 差のあるファイルを置き換える
```

2026-12-24 に ngspice-47（macOS、arm64）で実行し、1 つ目の表のすべてのファイルを再現しました。「差」は
最大の差で、その列の最大値に対する比です（メッシュだけは V）。多くのファイルはこの実行より古く、最初に書いた版は
記録されていません。`mosfet_2stage_amplifier_ac.cir` のコメントは、そのファイルを書いた版を ngspice-45.2 と
しています。ファイルの置き換えは期待値の変更なので、理由を書いて別のコミットにします
（[規則](../docs/DEVELOPMENT.ja.md#期待値と参照データ)）。

多くのデッキは、参照ファイル自体を書く `wrdata` コマンドで終わります。kirimaspice も v0.0.3 からこれを実行します。
ソースツリーの最上位で実行すると、ngspice の結果が kirimaspice の結果に置き換わります。別のフォルダーに空のフォルダー
`validation/` を作り、そこで実行してください。

| ファイル | デッキ | 差 | 読むテスト |
| --- | --- | --- | --- |
| `rc_lowpass_ac_ngspice.csv` | `rc_lowpass_ac.cir` | なし | `test_rc_ac_validation` |
| `rc_highpass_ac_`、`rlc_bandpass_ac_`、`rlc_bandstop_ac_ngspice.csv` | 同じ名前の `.cir` | なし | `test_filter_ac_validation` |
| `bjt_amplifier_ac_`、`mosfet_amplifier_ac_ngspice.csv` | 同じ名前の `.cir` | なし | `test_device_ac_validation` |
| `bjt_2stage_amplifier_ac_`、`bjt_darlington_ac_`、`mosfet_2stage_amplifier_ac_ngspice.csv` | 同じ名前の `.cir` | なし | `test_multistage_amplifier_ac_validation` |
| `diode_ac_ngspice.csv` | `tests/validation/diode_ac.cir` | 3·10<sup>−8</sup> | `test_device_ac_validation` |
| `diode_rectifier_ngspice.txt` | `diode_rectifier.cir` | 2·10<sup>−9</sup> | `test_transient_ngspice` |
| `bjt_amplifier_ngspice.txt` | `bjt_amplifier.cir` | 2·10<sup>−7</sup> | `test_transient_ngspice` |
| `rlc_resonance_ngspice_ref.txt` | `rlc_resonance_trap.cir` | 7·10<sup>−8</sup> | `test_rlc_high_q_final` |
| `rlc_resonance_bdf2_`、`rlc_resonance_bdf3_ngspice_ref.txt` | 同じ名前の `.cir` | 7·10<sup>−8</sup> | `test_rlc_high_q_*`、`test_rlc_bdf*_qsweep` |
| `rlc_resonance_R5_bdf2_`、`rlc_resonance_R5_bdf3_ngspice_ref.txt` | 同じ名前の `.cir` | 9·10<sup>−8</sup> | `test_rlc_bdf*_qsweep` |
| `rlc_resonance_R20_bdf2_`、`rlc_resonance_R20_bdf3_ngspice_ref.txt` | 同じ名前の `.cir` | 3·10<sup>−6</sup> | `test_rlc_bdf*_qsweep` |
| `xfmr_step_ngspice.txt` | `xfmr_step.cir` | この実行で作成 | `test_mutual_inductance` |
| `resistor_mesh_*_dc.csv` | `tests/validation/resistor_mesh_*.cir` | 5·10<sup>−7</sup> V | `test_large_scale_validation` |
| `tests/validation/results/tline_*_ngspice.txt` | `tests/validation/ngspice/tline_*.cir` | なし | `test_tline_ngspice` |

`bdf3` のファイルは、デッキが `maxord=3` を指定していても、`bdf2` のファイルと 1 バイトも違いません。
これらの回路では、ngspice-47 はどちらにも同じ波形を出します。したがって、3 次の方法の参照にはなりません。

次のものは `tools/check_references.py` では実行しません。

| ファイル | 作り方 | 版 |
| --- | --- | --- |
| `bsim4_inv_chain_tran_ref.txt` | `scripts/generate_bsim4_tran_ref.py`（`bsim4_inv_chain.cir` から） | ngspice-47 |
| `tests/validation/bsim4_temperature_refs.json` | `scripts/bench/generate_bsim4_temperature_refs.py` | ngspice-45.2 |
| `test_bsim4_comprehensive.cpp` の中の値 | `bsim4_vdsat_branch.cir` | ngspice-45.2 と ngspice-47 |

`rlc_resonance.cir` と `tests/validation/circuits/*.cir` には参照データがありません。過渡解析のセッションと
ソルバーのテストが読むデッキです。
