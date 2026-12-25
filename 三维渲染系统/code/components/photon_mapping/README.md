# PhotonMapping

完整中文操作说明：[`doc/lab4-user-guide.md`](../../../doc/lab4-user-guide.md)。

- `PhotonMapper.cpp`：面积光源发射、通量追踪、RR、镜面/玻璃、平衡光子 KD 树、无数量上限的固定半径密度估计（默认）及可选 kNN。原始点图不含当前材质染色或镜面/玻璃递归。
- `Adapter.cpp`：注册 PhotonMapping / PhotonMappingPoints / PhotonMappingCaustics，读取配置并保存结果。
- `Output.cpp`：BMP、RGB 能量统计 CSV、光子明细 CSV。
- `photon_mapping.cfg`：首次配置时复制到构建输出目录；后续配置不覆盖用户的本地修改。
- `PhotonMappingCheck.cpp`：真实场景导入、解析积分核验、KD 树穷举对照、能量账目、重复性与实际 DLL 对照。

从项目根运行 `./tools/build_photon_mapping.ps1 -WithChecks`。使用 `./tools/run_lab4_experiment.ps1 -Size 256 -Samples 4 -Depth 12 -Seeds 10` 采集，然后 `python ./tools/summarize_lab4.py` 汇总。

算法库依赖 RayTracingCore 的只读几何与求交，不修改实验三渲染算法。
