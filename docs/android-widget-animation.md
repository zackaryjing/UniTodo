# Android 小组件动效与快速添加

## 现象

从桌面小组件点「+」创建任务时，OriginOS 会播放一段「整页缩放回小组件/桌面」的动画，即使组件本身并没有放大。最初用浮动输入框时，输入框出现也有异常展开动画。

## 结论

- **开和关是两条系统路径。** 开是 Activity launch transition，应用可以通过 `ActivityOptions`、`overrideActivityTransition(OPEN)`、`windowAnimationStyle`、`FLAG_ACTIVITY_NO_ANIMATION` 影响它；关是任务结束时由系统 Shell/桌面重新组合的一次 CLOSE transition。
- **跨任务转场不能由应用自定义。** `overrideActivityTransition`、`overridePendingTransition`、`windowAnimationStyle` 只对同任务转场有效；从小组件启动的 Activity 属于跨任务启动，关闭动画由桌面播放。
- **桌面需要一个落点。** 关闭应用时，桌面会优先使用任务里的 launch cookie，其次寻找当前桌面页可见的应用图标。只有小组件、没有应用图标时，OriginOS 会走兜底动画，把当前桌面页整体缩放，看起来就像小组件从全屏缩回。此时任务里也没有落到图标的 launch cookie。
- **浮动输入框是问题放大器。** broadcast trampoline + `makeCustomAnimation(0, 0)` + `FLAG_ACTIVITY_NO_ANIMATION` 可以压掉浮动窗口的打开动画，但关闭仍由桌面播放；小窗口与桌面按整页应用设计的关闭动画不匹配，所以看起来特别奇怪。

## 当前实现

- 小组件的「+」不再启动浮动 `QuickActivity`，而是启动完整的 `MainActivity`，并带上 `EXTRA_QUICK_ADD`。
- `MainActivity` 在任务列表下方显示内联输入条；保存、取消和返回都在应用内完成。
- 小组件内仍可直接勾选完成、刷新。
- 这样创建任务就是一次正常的「整页应用打开/关闭」：打开是桌面标准的 widget → 应用过渡，关闭是应用 → 图标/组件，不再出现整页桌面的兜底缩放。

## OriginOS 使用建议

- 把 UniTodo 应用图标放在与小组件同一页桌面，或放入 Dock。这样即使桌面没有使用 launch cookie，也能按包名找到应用图标作为关闭落点，避免整页缩放的兜底动画。
- 在开发者选项里关闭窗口/过渡/动画时长缩放可以全局去掉系统动画，但会影响所有应用；不建议只为这个场景这么做。

## 验证

- 2026-12-11/12，vivo V2464A（Android 16，OriginOS）真机对比：
  - 浮动输入框 + 桌面只有小组件：关闭时整页桌面缩放，小组件看起来变大再缩回。
  - 完整应用 + 同页有应用图标：关闭时正常缩回图标/组件；打开为标准的整页应用过渡。
  - 完整应用 + 桌面只有小组件：仍可能走桌面兜底动画，因此保留「图标同页或 Dock」的建议。
- 相关代码：`android/app/src/main/java/dev/unitodo/MainActivity.kt`、`TodoWidget.kt`、`android/app/src/main/res/layout/activity_main.xml`。
