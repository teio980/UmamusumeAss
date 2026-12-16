# 设置界面统一标准（Avalonia）

Settings 页、Task Configuration 页以及以后任何设置界面，都只能用这套组件。
基准外观是 Settings 页；改外观只改 `Styles/SettingsDesign.axaml`，不要在页面里改。

| 需求 | 写法 |
| --- | --- |
| 一组设置（卡片） | `c:SettingGroup`：`Header`、`Icon`、可选 `Description`；操作按钮放 `SettingGroup.Footer` |
| 一项设置 | `c:SettingRow`：`Label`、可选 `Description`；左边文字，右边控件 |
| 单选 / 下拉 | `SettingRow` + `ComboBox`（`TaskSettingOption` 自动显示 Label，不写 ItemTemplate） |
| 是 / 否 | `SettingRow` + `ToggleSwitch`（不写 OnContent/OffContent） |
| 数字 | `SettingRow` + `ui:NumberBox`；绑定到字符串属性时用 `TextBox Classes="short"` |
| 文字 | `SettingRow` + `TextBox`（长内容 `Classes="wide"`） |
| 多选一组标签 | `SettingBlock` + `WrapPanel Classes="setting-options"` + `CheckBox` |
| 搜索列表 | `SettingBlock` + 搜索 `TextBox` + `ListBox Classes="setting-list"`；可多选时每项用 `CheckBox` |
| 列表项（角色/支援卡/比赛/技能） | `c:CatalogEntry`（横图加 `Classes="wide"`） |
| 列表项各自带一个选择（如事件选项） | `c:CatalogEntry` + `CatalogEntry.Field` 放 `ComboBox`；长列表用 `ListBox Classes="setting-list tall"` |
| 选择角色 | `c:TraineePicker` |
| 商店设置 | `c:ShopSettingsView` |
| 游戏道具 / 属性图标 | 组：`c:SettingGroup GameIcon="TpDrink"`；行：`c:SettingRow GameIcon="AlarmClock"`；勾选项：`CheckBox` 内放 `c:GameLabel Kind="Speed" Text="..."`；下拉项：`TaskSettingOption` 第三个参数传 `GameIconKind` |
| 页面 / 标签页容器 | `StackPanel Classes="setting-page"`；小标题 `TextBlock Classes="setting-section"` |

示例：

```xml
<c:SettingGroup Header="{DynamicResource ...}" Icon="Setting">
    <c:SettingRow Label="{DynamicResource ...}">
        <ComboBox ItemsSource="{Binding Options}" SelectedItem="{Binding SelectedOption}" />
    </c:SettingRow>
</c:SettingGroup>
```

禁止：直接用 `ui:SettingsExpander`、手写 `Border` 卡片、在设置页写 `Width` / `FontSize` / 颜色、
用 `CheckBox` 表示单个开关、复制一份选择器。`SettingsDesignTests` 会检查前三项和下拉框模板。
同一个东西出现第二次时，抽成 `Controls/` 下的组件。

官方图标放在 `Assets/GameIcons/`，由 `tools/crawl-ui-icons.py` 从 GameTora 下载（64px）。
新增图标：在脚本 `ICONS` 和 `src/Umamusume.AppCore/Services/GameIconKind.cs` 的 `GameIconKind` 里各加一项，再运行脚本；
`GameIconsTests` 会检查两边一致。菜单按钮图标（礼物盒、任务、商店、育成、队伍竞技场）没有单独的下载源，
是从游戏截图抠出来的（抠完整的单个图形，不要把宽按钮硬裁成方块），登记在脚本的 `CUT_ICONS`。任务对应的图标统一走 `GameIcons.KindForTask`。
只有游戏里用同一个图标表示同一个东西时才用（道具本身、支援卡类型、游戏里的同一个入口按钮）；
不要拿道具图标去"象征"功能（例如继承、日志、连接），这些继续用 Fluent `Icon`。
