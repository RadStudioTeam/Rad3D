# 内存归因补记：Allocations 10 秒空闲采样（inconclusive）

2026-12-22 · [长稳内存归因](ipad-soak-diagnostic.md) · [30 分钟长稳](ipad-soak-30min.md) · [视口复用对照](ipad-viewport-reuse.md) · [当前状态](../../STATUS.md)

## 结论

为继续解释 30 分钟长稳的 `resident_size` 慢增长（约 +36–37 MB），用 `xctrace` 的 **Allocations** 模板对模拟器中的 `Rad3DiPad` 做了 10.98 秒空闲附着采样。结果**不能**给出泄漏归因，只能确认一个边界：

- Allocations Statistics：`All Heap & Anonymous VM` persistent **13,529,792 字节（约 12.9 MiB）**，persistent allocations **81,211**；`All Heap Allocations` persistent 13,529,792 字节；`All Anonymous VM` persistent 0。
- 同一时期同类探针里模拟器 `resident_size` 约 **272–303 MB**；因此模拟器 resident 的大部分不是这块 heap 对象（更可能是 Metal/CoreAnimation/VM/压缩/可回收缓存），**不能用 heap 13 MiB 解释或排除 resident 增长**。
- 尝试导出同一 trace 的 `VM Tracker` 的 `Regions Map`，在 10 秒 deferred 采样中为空；没有拿到 VM 区域/IOKit/压缩内存分解。
- 没有做 30 分钟带调用栈/保留栈的 Allocations、Metal System Trace 或真机 trace；也没有做 heap 增长前后差分。**Allocations 结果不构成泄漏结论，也不改变“resident 慢增长仍需归因”的判断。**

## 命令与证据

```sh
xcrun xctrace record --template 'Allocations' \
  --device '<simulator UDID>' --attach 'Rad3DiPad' --time-limit 10s \
  --output build/m32-alloc.trace
xcrun xctrace export --input build/m32-alloc.trace --xpath \
  '/trace-toc/run[@number="1"]/tracks/track[@name="Allocations"]/details/detail[@name="Statistics"]'
```

```text
<row category="All Heap &amp; Anonymous VM" persistent-bytes="13529792" count-persistent="81211" total-bytes="13924288" .../>
<row category="All Heap Allocations" persistent-bytes="13529792" count-persistent="81211" .../>
<row category="All Anonymous VM" persistent-bytes="0" count-persistent="0" total-bytes="393216" transient-bytes="393216" .../>
```

- Trace：`build/m32-alloc.trace`（14 MB，本地构建证据，不提交）；日志 `build/m32-xctrace.log`；VM Tracker 导出 `build/m32-vm-regions.xml`（空）。
- `xctrace` 附着的是模拟器（iPad (A16) Simulator 27.3）；不是真机，不是 30 分钟长稳，也不是人工操作。

## 下一步（仍待做）

1. 用更长的 Allocations + 保留调用栈/VM Tracker，或 Metal System Trace，区分 SwiftUI/MTKView/OCCT 分配与 GPU/CA 缓存。
2. 在真机上做带诊断的 30 分钟 trace（或分段前后 snapshot + heap 差分），观察 resident +36 MB 是否来自 heap、Metal 或压缩/可回收页。
3. 如确认视口/MTKView 缓存，再评估复用之外的对象生命周期/autorelease 修复；当前不把优化方向当成已证明原因。
