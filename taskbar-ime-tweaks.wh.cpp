// ==WindhawkMod==
// @id              taskbar-ime-tweaks
// @name            Taskbar IME Tweaks
// @description     Customize the Windows 11 taskbar IME / language indicator: fixed anti-jitter width, centered compact icons, baseline alignment, margins, and optional repositioning to the left of the tray chevron (^).
// @version         1.5.0
// @author          BoYanZh
// @github          https://github.com/BoYanZh
// @include         explorer.exe
// @architecture    x86-64
// @compilerOptions -DWINVER=0x0A00 -lole32 -loleaut32 -lruntimeobject -lversion
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# Taskbar IME Tweaks

Customizes the Windows 11 system tray IME / language indicator
(`NonActivatableStack`, e.g. `中` / `拼` / `ENG`):

- **Fixed anti-jitter width**: Locks the IME container minimum width to 2 icons
  (`2 × imeIconWidth`) with configurable alignment (`center` / `right` / `left`)
  so switching between 2-icon IME (e.g. Chinese) and 1-icon IME (e.g. English)
  causes zero horizontal shifting on the taskbar.
- **Uniform compact icon width**: Normalizes the oversized default language
  button width (44 DIP) and centers glyphs cleanly inside the hover box.
- **Baseline alignment**: Optional top offset (in DIPs) for the main language
  indicator (`拼` / `ENG`) to align its vertical baseline with the IME mode icon
  (`中`).
- **Optional repositioning**: Keep the IME indicator in its native position or
  move it to the left of the tray overflow chevron (`^`) and pinned icons.
- **Clean unload**: Restores original order, widths, margins, and alignment when
  disabled or unloaded without restarting `explorer.exe`.
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- imePosition: default
  $name: IME position
  $description: Where to place the IME / language indicator on the system tray.
  $options:
  - default: Native position (default)
  - leftOfChevron: Left of tray chevron (^)
- imeIconWidth: 30
  $name: IME icon width
  $description: >-
    Width (in DIPs) of each IME icon inside NonActivatableStack.
    Set to 0 to keep the Windows default width.
- imeMarginLeft: 0
  $name: IME container left margin
  $description: Left margin (in DIPs) of the IME stack container.
- imeMarginRight: 0
  $name: IME container right margin
  $description: Right margin (in DIPs) of the IME stack container.
- imeLangTopOffset: 1
  $name: Language icon top offset
  $description: >-
    Top margin offset (in DIPs) for the main language icon (e.g. 拼 / ENG)
    to align its baseline with the IME mode icon (e.g. 中).
- lockTwoIconWidth: true
  $name: Lock minimum width to 2 icons (prevent jitter)
  $description: >-
    Keeps the IME container at least 2 icons wide so switching between
    2-icon IME (e.g. Chinese) and 1-icon IME (e.g. English) does not
    shift surrounding taskbar items.
- lockedWidthAlignment: center
  $name: Alignment when width is locked
  $description: Horizontal alignment of the IME icons inside the 2-icon container.
  $options:
  - center: Center
  - right: Right
  - left: Left
*/
// ==/WindhawkModSettings==

#include <windhawk_utils.h>

#undef GetCurrentTime

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Media.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <list>
#include <optional>
#include <string>
#include <vector>

using namespace winrt::Windows::UI::Xaml;

enum class ImePosition {
    Default,
    LeftOfChevron,
};

struct {
    ImePosition imePosition;
    int imeIconWidth;
    int imeMarginLeft;
    int imeMarginRight;
    int imeLangTopOffset;
    bool lockTwoIconWidth;
    HorizontalAlignment lockedWidthAlignment;
} g_settings;

std::atomic<bool> g_systemTrayModuleHooked;
std::atomic<bool> g_unloading;

std::optional<std::list<FrameworkElement::Loaded_revoker>> g_autoRevokerList;

struct SavedGridColumn {
    winrt::weak_ref<FrameworkElement> element;
    int originalCol;
};

struct SavedGridState {
    winrt::weak_ref<Controls::Grid> grid;
    std::vector<SavedGridColumn> columns;
    std::vector<GridLength> originalColWidths;
};

struct SavedPanelState {
    winrt::weak_ref<Controls::Panel> panel;
    winrt::weak_ref<FrameworkElement> imeStack;
    uint32_t originalIndex;
};

struct SavedMarginState {
    winrt::weak_ref<FrameworkElement> element;
    Thickness originalMargin;
};

struct SavedWidthState {
    winrt::weak_ref<FrameworkElement> element;
    double originalWidth;
    double originalMinWidth;
    Thickness originalMargin;
    HorizontalAlignment originalHAlign;
    bool hasPadding;
    Thickness originalPadding;
};

struct VisibilityCallbackEntry {
    winrt::weak_ref<FrameworkElement> element;
    int64_t token;
};

std::optional<std::vector<SavedGridState>> g_savedGridStates;
std::optional<std::vector<SavedPanelState>> g_savedPanelStates;
std::optional<std::vector<SavedMarginState>> g_savedMarginStates;
std::optional<std::vector<SavedWidthState>> g_savedWidthStates;
std::optional<std::vector<VisibilityCallbackEntry>> g_visibilityCallbacks;
bool g_inApplyImeSizing = false;

constexpr PCWSTR kImeStackName = L"NonActivatableStack";
constexpr PCWSTR kNotifyStackName = L"NotifyIconStack";

FrameworkElement EnumChildElements(
    FrameworkElement element,
    std::function<bool(FrameworkElement)> enumCallback) {
    int childrenCount = Media::VisualTreeHelper::GetChildrenCount(element);

    for (int i = 0; i < childrenCount; i++) {
        auto child = Media::VisualTreeHelper::GetChild(element, i)
                         .try_as<FrameworkElement>();
        if (!child) {
            continue;
        }

        if (enumCallback(child)) {
            return child;
        }
    }

    return nullptr;
}

FrameworkElement FindChildByName(FrameworkElement element, PCWSTR name) {
    return EnumChildElements(element, [name](FrameworkElement child) {
        return child.Name() == name;
    });
}

FrameworkElement FindChildByClassName(FrameworkElement element,
                                      PCWSTR className) {
    return EnumChildElements(element, [className](FrameworkElement child) {
        return winrt::get_class_name(child) == className;
    });
}

FrameworkElement FindChildPanel(FrameworkElement element) {
    return EnumChildElements(element, [](FrameworkElement child) {
        return child.try_as<Controls::Panel>() != nullptr;
    });
}

FrameworkElement GetParentElementByName(FrameworkElement element, PCWSTR name) {
    DependencyObject current = element;
    while (current) {
        current = Media::VisualTreeHelper::GetParent(current);
        auto fe = current.try_as<FrameworkElement>();
        if (fe && fe.Name() == name) {
            return fe;
        }
    }
    return nullptr;
}

FrameworkElement FindSystemTrayFrame(FrameworkElement xamlRootContent) {
    if (winrt::get_class_name(xamlRootContent) != L"Taskbar.TaskbarFrame") {
        return FindChildByClassName(xamlRootContent,
                                    L"SystemTray.SystemTrayFrame");
    }

    FrameworkElement child = xamlRootContent;
    if (!(child = FindChildByName(child, L"RootGrid")) ||
        !(child = FindChildByName(child, L"TaskbarFrameRepeater"))) {
        return nullptr;
    }

    FrameworkElement systemTrayFrame = nullptr;
    EnumChildElements(child, [&systemTrayFrame](FrameworkElement item) {
        if (winrt::get_class_name(item) != L"Taskbar.TaskbarExtensionElement") {
            return false;
        }

        auto extensionElement = item.try_as<Controls::ContentControl>();
        auto content =
            extensionElement
                ? extensionElement.Content().try_as<FrameworkElement>()
                : nullptr;
        if (!content ||
            winrt::get_class_name(content) != L"SystemTray.SystemTrayFrame") {
            return false;
        }

        systemTrayFrame = content;
        return true;
    });

    return systemTrayFrame;
}

void SaveMarginOnce(FrameworkElement fe) {
    if (!g_savedMarginStates) {
        g_savedMarginStates.emplace();
    }
    for (const auto& s : *g_savedMarginStates) {
        if (auto el = s.element.get(); el && el == fe) {
            return;
        }
    }
    g_savedMarginStates->push_back({fe, fe.Margin()});
}

void RestoreMargins() {
    if (!g_savedMarginStates) {
        return;
    }
    for (const auto& s : *g_savedMarginStates) {
        if (auto el = s.element.get()) {
            el.Margin(s.originalMargin);
            el.InvalidateMeasure();
            el.InvalidateArrange();
        }
    }
    g_savedMarginStates->clear();
}

void SaveWidthOnce(FrameworkElement fe) {
    if (!g_savedWidthStates) {
        g_savedWidthStates.emplace();
    }
    for (const auto& s : *g_savedWidthStates) {
        if (auto el = s.element.get(); el && el == fe) {
            return;
        }
    }
    SavedWidthState st{};
    st.element = fe;
    st.originalWidth = fe.Width();
    st.originalMinWidth = fe.MinWidth();
    st.originalMargin = fe.Margin();
    st.originalHAlign = fe.HorizontalAlignment();
    if (auto ctrl = fe.try_as<Controls::Control>()) {
        st.hasPadding = true;
        st.originalPadding = ctrl.Padding();
    } else if (auto grid = fe.try_as<Controls::Grid>()) {
        st.hasPadding = true;
        st.originalPadding = grid.Padding();
    } else if (auto sp = fe.try_as<Controls::StackPanel>()) {
        st.hasPadding = true;
        st.originalPadding = sp.Padding();
    } else if (auto tb = fe.try_as<Controls::TextBlock>()) {
        st.hasPadding = true;
        st.originalPadding = tb.Padding();
    }
    g_savedWidthStates->push_back(st);
}

void RestoreWidths() {
    if (!g_savedWidthStates) {
        return;
    }
    for (const auto& s : *g_savedWidthStates) {
        if (auto el = s.element.get()) {
            el.Width(s.originalWidth);
            el.MinWidth(s.originalMinWidth);
            el.Margin(s.originalMargin);
            el.HorizontalAlignment(s.originalHAlign);
            if (s.hasPadding) {
                if (auto ctrl = el.try_as<Controls::Control>()) {
                    ctrl.Padding(s.originalPadding);
                } else if (auto grid = el.try_as<Controls::Grid>()) {
                    grid.Padding(s.originalPadding);
                } else if (auto sp = el.try_as<Controls::StackPanel>()) {
                    sp.Padding(s.originalPadding);
                } else if (auto tb = el.try_as<Controls::TextBlock>()) {
                    tb.Padding(s.originalPadding);
                }
            }
            el.InvalidateMeasure();
            el.InvalidateArrange();
        }
    }
    g_savedWidthStates->clear();
}

void NormalizeInnerContent(FrameworkElement el, double targetW, int depth) {
    if (!el || depth > 8) {
        return;
    }

    SaveWidthOnce(el);

    if (el.MinWidth() > 0.0) {
        el.MinWidth(0.0);
    }
    double w = el.Width();
    if (!std::isnan(w) && w > targetW) {
        el.Width(std::numeric_limits<double>::quiet_NaN());
    }

    Thickness m = el.Margin();
    bool marginChanged = false;
    if (m.Left != 0.0 || m.Right != 0.0) {
        m.Left = 0.0;
        m.Right = 0.0;
        marginChanged = true;
    }

    auto className = winrt::get_class_name(el);
    if (g_settings.imeLangTopOffset != 0 &&
        (className == L"SystemTray.LanguageTextIconContent" ||
         className == L"SystemTray.LanguageImageIconContent")) {
        double desiredTop = static_cast<double>(g_settings.imeLangTopOffset);
        if (m.Top != desiredTop) {
            m.Top = desiredTop;
            marginChanged = true;
        }
    }

    if (marginChanged) {
        el.Margin(m);
    }

    if (auto ctrl = el.try_as<Controls::Control>()) {
        Thickness p = ctrl.Padding();
        if (p.Left != 0.0 || p.Right != 0.0) {
            p.Left = 0.0;
            p.Right = 0.0;
            ctrl.Padding(p);
        }
    } else if (auto grid = el.try_as<Controls::Grid>()) {
        Thickness p = grid.Padding();
        if (p.Left != 0.0 || p.Right != 0.0) {
            p.Left = 0.0;
            p.Right = 0.0;
            grid.Padding(p);
        }
    } else if (auto sp = el.try_as<Controls::StackPanel>()) {
        Thickness p = sp.Padding();
        if (p.Left != 0.0 || p.Right != 0.0) {
            p.Left = 0.0;
            p.Right = 0.0;
            sp.Padding(p);
        }
    } else if (auto tb = el.try_as<Controls::TextBlock>()) {
        Thickness p = tb.Padding();
        if (p.Left != 0.0 || p.Right != 0.0) {
            p.Left = 0.0;
            p.Right = 0.0;
            tb.Padding(p);
        }
    }

    el.HorizontalAlignment(HorizontalAlignment::Center);

    int count = Media::VisualTreeHelper::GetChildrenCount(el);
    for (int i = 0; i < count; i++) {
        if (auto child = Media::VisualTreeHelper::GetChild(el, i)
                             .try_as<FrameworkElement>()) {
            NormalizeInnerContent(child, targetW, depth + 1);
        }
    }
}

void UnregisterVisibilityCallbacks() {
    if (!g_visibilityCallbacks) {
        return;
    }
    for (const auto& entry : *g_visibilityCallbacks) {
        if (auto el = entry.element.get()) {
            el.UnregisterPropertyChangedCallback(
                UIElement::VisibilityProperty(), entry.token);
        }
    }
    g_visibilityCallbacks->clear();
}

void WatchVisibilityOnce(FrameworkElement el,
                         winrt::weak_ref<FrameworkElement> imeStackWeak);

void ApplyImeStackSizing(FrameworkElement imeStack) {
    if (!imeStack || g_inApplyImeSizing || g_unloading) {
        return;
    }

    g_inApplyImeSizing = true;
    struct ResetGuard {
        ~ResetGuard() { g_inApplyImeSizing = false; }
    } resetGuard;

    SaveMarginOnce(imeStack);
    Thickness m = imeStack.Margin();
    m.Left = static_cast<double>(g_settings.imeMarginLeft);
    m.Right = static_cast<double>(g_settings.imeMarginRight);
    imeStack.Margin(m);

    double targetW = g_settings.imeIconWidth > 0
                         ? static_cast<double>(g_settings.imeIconWidth)
                         : 32.0;

    auto content = FindChildByName(imeStack, L"Content");
    auto iconStack = content ? FindChildByName(content, L"IconStack") : nullptr;

    if (g_settings.lockTwoIconWidth) {
        SaveWidthOnce(imeStack);
        imeStack.MinWidth(targetW * 2.0);
        if (content) {
            SaveWidthOnce(content);
            content.HorizontalAlignment(g_settings.lockedWidthAlignment);
        }
        if (iconStack) {
            SaveWidthOnce(iconStack);
            iconStack.HorizontalAlignment(g_settings.lockedWidthAlignment);
        }
    }

    if (!iconStack) {
        return;
    }

    FrameworkElement child = iconStack;
    if (!(child = FindChildByClassName(
              child, L"Windows.UI.Xaml.Controls.ItemsPresenter")) ||
        !(child = FindChildPanel(child))) {
        return;
    }

    if (g_settings.imeIconWidth <= 0 && g_settings.imeLangTopOffset == 0) {
        imeStack.InvalidateMeasure();
        imeStack.InvalidateArrange();
        return;
    }

    struct IconEntry {
        FrameworkElement item;
        FrameworkElement iconView;
        bool isVisible;
    };
    std::vector<IconEntry> entries;
    int visibleCount = 0;
    winrt::weak_ref<FrameworkElement> imeStackWeak = imeStack;

    EnumChildElements(child, [&](FrameworkElement item) {
        if (winrt::get_class_name(item) !=
            L"Windows.UI.Xaml.Controls.ContentPresenter") {
            return false;
        }
        auto iconView = FindChildByName(item, L"SystemTrayIcon");
        if (!iconView) {
            return false;
        }

        WatchVisibilityOnce(item, imeStackWeak);
        WatchVisibilityOnce(iconView, imeStackWeak);

        bool vis = (item.Visibility() == Visibility::Visible &&
                    iconView.Visibility() == Visibility::Visible);
        if (vis) {
            visibleCount++;
        }
        entries.push_back({item, iconView, vis});
        return false;
    });

    double effectiveW =
        (g_settings.lockTwoIconWidth && visibleCount == 1)
            ? (targetW * 2.0)
            : targetW;

    for (const auto& entry : entries) {
        auto const& iconView = entry.iconView;
        double w = entry.isVisible ? effectiveW : targetW;

        if (g_settings.imeIconWidth > 0) {
            SaveWidthOnce(iconView);
            iconView.Width(w);
            iconView.MinWidth(0);
        }

        if (auto containerGrid = FindChildByName(iconView, L"ContainerGrid")) {
            if (g_settings.imeIconWidth > 0) {
                SaveWidthOnce(containerGrid);
                containerGrid.Width(w);
                containerGrid.MinWidth(0);
                Thickness cm = containerGrid.Margin();
                cm.Left = 0;
                cm.Right = 0;
                containerGrid.Margin(cm);
                if (auto g = containerGrid.try_as<Controls::Grid>()) {
                    Thickness gp = g.Padding();
                    gp.Left = 0;
                    gp.Right = 0;
                    g.Padding(gp);
                }
            }

            if (auto cp = FindChildByName(containerGrid, L"ContentPresenter")) {
                NormalizeInnerContent(cp, w, 0);
            }
        }
    }

    imeStack.InvalidateMeasure();
    imeStack.InvalidateArrange();
}

void WatchVisibilityOnce(FrameworkElement el,
                         winrt::weak_ref<FrameworkElement> imeStackWeak) {
    if (!g_visibilityCallbacks) {
        g_visibilityCallbacks.emplace();
    }
    for (const auto& entry : *g_visibilityCallbacks) {
        if (auto existing = entry.element.get(); existing && existing == el) {
            return;
        }
    }
    int64_t token = el.RegisterPropertyChangedCallback(
        UIElement::VisibilityProperty(),
        [imeStackWeak](DependencyObject const&, DependencyProperty const&) {
            if (g_unloading) {
                return;
            }
            if (auto stack = imeStackWeak.get()) {
                ApplyImeStackSizing(stack);
            }
        });
    g_visibilityCallbacks->push_back({el, token});
}

void RestoreOrderForContainer(FrameworkElement systemTrayFrameGrid) {
    if (auto grid = systemTrayFrameGrid.try_as<Controls::Grid>()) {
        if (!g_savedGridStates) {
            return;
        }
        for (auto it = g_savedGridStates->begin();
             it != g_savedGridStates->end();) {
            auto savedGrid = it->grid.get();
            if (!savedGrid) {
                it = g_savedGridStates->erase(it);
                continue;
            }
            if (savedGrid == grid) {
                for (const auto& sc : it->columns) {
                    if (auto fe = sc.element.get()) {
                        Controls::Grid::SetColumn(fe, sc.originalCol);
                    }
                }
                auto colDefs = grid.ColumnDefinitions();
                if (colDefs.Size() == it->originalColWidths.size()) {
                    for (uint32_t i = 0; i < colDefs.Size(); i++) {
                        colDefs.GetAt(i).Width(it->originalColWidths[i]);
                    }
                }
                grid.InvalidateMeasure();
                grid.InvalidateArrange();
                it = g_savedGridStates->erase(it);
                return;
            }
            ++it;
        }
        return;
    }

    if (auto panel = systemTrayFrameGrid.try_as<Controls::Panel>()) {
        if (!g_savedPanelStates) {
            return;
        }
        auto children = panel.Children();
        uint32_t count = children.Size();
        for (auto it = g_savedPanelStates->begin();
             it != g_savedPanelStates->end();) {
            auto savedPanel = it->panel.get();
            if (!savedPanel) {
                it = g_savedPanelStates->erase(it);
                continue;
            }
            if (savedPanel == panel) {
                auto savedIme = it->imeStack.get();
                if (savedIme && count > 0) {
                    uint32_t curIdx = 0;
                    if (children.IndexOf(savedIme, curIdx)) {
                        uint32_t targetIdx =
                            std::min(it->originalIndex, count - 1);
                        if (curIdx != targetIdx) {
                            children.Move(curIdx, targetIdx);
                            panel.InvalidateMeasure();
                            panel.InvalidateArrange();
                        }
                    }
                }
                it = g_savedPanelStates->erase(it);
                return;
            }
            ++it;
        }
    }
}

bool ApplySystemTrayFrameGridOrder(FrameworkElement systemTrayFrameGrid,
                                   bool restore) {
    if (restore) {
        RestoreOrderForContainer(systemTrayFrameGrid);
        return true;
    }

    bool moveLeft = (g_settings.imePosition == ImePosition::LeftOfChevron);
    if (!moveLeft) {
        RestoreOrderForContainer(systemTrayFrameGrid);
    }

    // Case 1: Grid container
    if (auto grid = systemTrayFrameGrid.try_as<Controls::Grid>()) {
        auto children = grid.Children();
        uint32_t count = children.Size();

        FrameworkElement notifyStack = nullptr;
        FrameworkElement imeStack = nullptr;

        for (uint32_t i = 0; i < count; i++) {
            auto fe = children.GetAt(i).try_as<FrameworkElement>();
            if (!fe) {
                continue;
            }
            auto name = fe.Name();
            if (name == kNotifyStackName) {
                notifyStack = fe;
            } else if (name == kImeStackName) {
                imeStack = fe;
            }
        }

        if (!imeStack) {
            return false;
        }

        ApplyImeStackSizing(imeStack);

        if (!moveLeft || !notifyStack) {
            return true;
        }

        int notifyCol = Controls::Grid::GetColumn(notifyStack);
        int imeCol = Controls::Grid::GetColumn(imeStack);

        if (imeCol <= notifyCol) {
            return true;
        }

        if (!g_savedGridStates) {
            g_savedGridStates.emplace();
        }
        bool alreadySaved = false;
        for (const auto& s : *g_savedGridStates) {
            if (auto sg = s.grid.get(); sg && sg == grid) {
                alreadySaved = true;
                break;
            }
        }
        if (!alreadySaved) {
            SavedGridState state;
            state.grid = grid;
            for (uint32_t i = 0; i < count; i++) {
                if (auto fe = children.GetAt(i).try_as<FrameworkElement>()) {
                    state.columns.push_back(
                        {fe, Controls::Grid::GetColumn(fe)});
                }
            }
            auto colDefs = grid.ColumnDefinitions();
            for (uint32_t i = 0; i < colDefs.Size(); i++) {
                state.originalColWidths.push_back(colDefs.GetAt(i).Width());
            }
            g_savedGridStates->push_back(std::move(state));
        }

        for (uint32_t i = 0; i < count; i++) {
            auto fe = children.GetAt(i).try_as<FrameworkElement>();
            if (!fe || fe == imeStack) {
                continue;
            }
            int col = Controls::Grid::GetColumn(fe);
            if (col >= notifyCol && col < imeCol) {
                Controls::Grid::SetColumn(fe, col + 1);
            }
        }
        Controls::Grid::SetColumn(imeStack, notifyCol);

        auto colDefs = grid.ColumnDefinitions();
        if (imeCol < (int)colDefs.Size() && notifyCol >= 0) {
            GridLength imeWidth = colDefs.GetAt(imeCol).Width();
            for (int c = imeCol; c > notifyCol; c--) {
                colDefs.GetAt(c).Width(colDefs.GetAt(c - 1).Width());
            }
            colDefs.GetAt(notifyCol).Width(imeWidth);
        }

        grid.InvalidateMeasure();
        grid.InvalidateArrange();
        return true;
    }

    // Case 2: StackPanel (or other Panel) container
    if (auto panel = systemTrayFrameGrid.try_as<Controls::Panel>()) {
        auto children = panel.Children();
        uint32_t count = children.Size();

        uint32_t notifyIdx = UINT32_MAX;
        uint32_t imeIdx = UINT32_MAX;
        FrameworkElement imeStack = nullptr;

        for (uint32_t i = 0; i < count; i++) {
            auto fe = children.GetAt(i).try_as<FrameworkElement>();
            if (!fe) {
                continue;
            }
            auto name = fe.Name();
            if (name == kNotifyStackName) {
                notifyIdx = i;
            } else if (name == kImeStackName) {
                imeIdx = i;
                imeStack = fe;
            }
        }

        if (!imeStack) {
            return false;
        }

        ApplyImeStackSizing(imeStack);

        if (!moveLeft || notifyIdx == UINT32_MAX) {
            return true;
        }

        if (imeIdx <= notifyIdx) {
            return true;
        }

        if (!g_savedPanelStates) {
            g_savedPanelStates.emplace();
        }
        bool alreadySaved = false;
        for (const auto& s : *g_savedPanelStates) {
            if (auto sp = s.panel.get(); sp && sp == panel) {
                alreadySaved = true;
                break;
            }
        }
        if (!alreadySaved) {
            g_savedPanelStates->push_back({panel, imeStack, imeIdx});
        }

        children.Move(imeIdx, notifyIdx);
        panel.InvalidateMeasure();
        panel.InvalidateArrange();
        return true;
    }

    return false;
}

bool ApplyToXamlRoot(XamlRoot xamlRoot, bool restore) {
    FrameworkElement child = xamlRoot.Content().try_as<FrameworkElement>();
    if (!child) {
        return false;
    }
    auto systemTrayFrame = FindSystemTrayFrame(child);
    if (!systemTrayFrame) {
        return false;
    }
    auto systemTrayFrameGrid =
        FindChildByName(systemTrayFrame, L"SystemTrayFrameGrid");
    if (!systemTrayFrameGrid) {
        return false;
    }
    return ApplySystemTrayFrameGridOrder(systemTrayFrameGrid, restore);
}

using IconView_IconView_t = void*(WINAPI*)(void* pThis);
IconView_IconView_t IconView_IconView_Original;
void* WINAPI IconView_IconView_Hook(void* pThis) {
    void* ret = IconView_IconView_Original(pThis);

    if (g_unloading) {
        return ret;
    }

    FrameworkElement iconView = nullptr;
    ((IUnknown**)pThis)[1]->QueryInterface(winrt::guid_of<FrameworkElement>(),
                                           winrt::put_abi(iconView));
    if (!iconView) {
        return ret;
    }

    if (!g_autoRevokerList) {
        g_autoRevokerList.emplace();
    }

    g_autoRevokerList->emplace_back();
    auto autoRevokerIt = g_autoRevokerList->end();
    --autoRevokerIt;

    *autoRevokerIt = iconView.Loaded(
        winrt::auto_revoke_t{},
        [autoRevokerIt](winrt::Windows::Foundation::IInspectable const& sender,
                        RoutedEventArgs const&) {
            if (g_autoRevokerList) {
                g_autoRevokerList->erase(autoRevokerIt);
            }

            if (g_unloading) {
                return;
            }

            auto fe = sender.try_as<FrameworkElement>();
            if (!fe) {
                return;
            }

            if (auto grid =
                    GetParentElementByName(fe, L"SystemTrayFrameGrid")) {
                ApplySystemTrayFrameGridOrder(grid, false);
            }
        });

    return ret;
}

void* CTaskBand_ITaskListWndSite_vftable;
void* CSecondaryTaskBand_ITaskListWndSite_vftable;

using CTaskBand_GetTaskbarHost_t = void*(WINAPI*)(void* pThis, void** result);
CTaskBand_GetTaskbarHost_t CTaskBand_GetTaskbarHost_Original;

void* TaskbarHost_FrameHeight_Original;

using CSecondaryTaskBand_GetTaskbarHost_t = void*(WINAPI*)(void* pThis,
                                                           void** result);
CSecondaryTaskBand_GetTaskbarHost_t CSecondaryTaskBand_GetTaskbarHost_Original;

using std__Ref_count_base__Decref_t = void(WINAPI*)(void* pThis);
std__Ref_count_base__Decref_t std__Ref_count_base__Decref_Original;

XamlRoot XamlRootFromTaskbarHostSharedPtr(void* taskbarHostSharedPtr[2]) {
    if (!taskbarHostSharedPtr[0] && !taskbarHostSharedPtr[1]) {
        return nullptr;
    }

    size_t taskbarElementIUnknownOffset = 0x10;

#if defined(_M_X64)
    {
        const BYTE* b = (const BYTE*)TaskbarHost_FrameHeight_Original;
        if (b[0] == 0x48 && b[1] == 0x83 && b[2] == 0xEC && b[4] == 0x48 &&
            b[5] == 0x83 && b[6] == 0xC1 && b[7] <= 0x7F) {
            taskbarElementIUnknownOffset = b[7];
        }
    }
#endif

    auto* taskbarElementIUnknown =
        *(IUnknown**)((BYTE*)taskbarHostSharedPtr[0] +
                      taskbarElementIUnknownOffset);

    FrameworkElement taskbarElement = nullptr;
    taskbarElementIUnknown->QueryInterface(winrt::guid_of<FrameworkElement>(),
                                           winrt::put_abi(taskbarElement));

    auto result = taskbarElement ? taskbarElement.XamlRoot() : nullptr;

    std__Ref_count_base__Decref_Original(taskbarHostSharedPtr[1]);

    return result;
}

XamlRoot GetTaskbarXamlRoot(HWND hTaskbarWnd) {
    HWND hTaskSwWnd = (HWND)GetProp(hTaskbarWnd, L"TaskbandHWND");
    if (!hTaskSwWnd) {
        return nullptr;
    }

    void* taskBand = (void*)GetWindowLongPtr(hTaskSwWnd, 0);
    void* taskBandForTaskListWndSite = taskBand;
    for (int i = 0; *(void**)taskBandForTaskListWndSite !=
                    CTaskBand_ITaskListWndSite_vftable;
         i++) {
        if (i == 20) {
            return nullptr;
        }
        taskBandForTaskListWndSite = (void**)taskBandForTaskListWndSite + 1;
    }

    void* taskbarHostSharedPtr[2]{};
    CTaskBand_GetTaskbarHost_Original(taskBandForTaskListWndSite,
                                      taskbarHostSharedPtr);

    return XamlRootFromTaskbarHostSharedPtr(taskbarHostSharedPtr);
}

XamlRoot GetSecondaryTaskbarXamlRoot(HWND hSecondaryTaskbarWnd) {
    HWND hTaskSwWnd =
        (HWND)FindWindowEx(hSecondaryTaskbarWnd, nullptr, L"WorkerW", nullptr);
    if (!hTaskSwWnd) {
        return nullptr;
    }

    void* taskBand = (void*)GetWindowLongPtr(hTaskSwWnd, 0);
    void* taskBandForTaskListWndSite = taskBand;
    for (int i = 0; *(void**)taskBandForTaskListWndSite !=
                    CSecondaryTaskBand_ITaskListWndSite_vftable;
         i++) {
        if (i == 20) {
            return nullptr;
        }
        taskBandForTaskListWndSite = (void**)taskBandForTaskListWndSite + 1;
    }

    void* taskbarHostSharedPtr[2]{};
    CSecondaryTaskBand_GetTaskbarHost_Original(taskBandForTaskListWndSite,
                                               taskbarHostSharedPtr);

    return XamlRootFromTaskbarHostSharedPtr(taskbarHostSharedPtr);
}

HWND FindCurrentProcessTaskbarWnd() {
    HWND hTaskbarWnd = nullptr;
    EnumWindows(
        [](HWND hWnd, LPARAM lParam) -> BOOL {
            DWORD dwProcessId;
            WCHAR className[32];
            if (GetWindowThreadProcessId(hWnd, &dwProcessId) &&
                dwProcessId == GetCurrentProcessId() &&
                GetClassName(hWnd, className, ARRAYSIZE(className)) &&
                _wcsicmp(className, L"Shell_TrayWnd") == 0) {
                *(HWND*)lParam = hWnd;
                return FALSE;
            }
            return TRUE;
        },
        (LPARAM)&hTaskbarWnd);
    return hTaskbarWnd;
}

using RunFromWindowThreadProc_t = void(WINAPI*)(void* parameter);

bool RunFromWindowThread(HWND hWnd,
                         RunFromWindowThreadProc_t proc,
                         void* procParam) {
    static const UINT runFromWindowThreadRegisteredMsg =
        RegisterWindowMessage(L"Windhawk_RunFromWindowThread_" WH_MOD_ID);

    struct RUN_FROM_WINDOW_THREAD_PARAM {
        RunFromWindowThreadProc_t proc;
        void* procParam;
    };

    DWORD dwThreadId = GetWindowThreadProcessId(hWnd, nullptr);
    if (dwThreadId == 0) {
        return false;
    }

    if (dwThreadId == GetCurrentThreadId()) {
        proc(procParam);
        return true;
    }

    HHOOK hook = SetWindowsHookEx(
        WH_CALLWNDPROC,
        [](int nCode, WPARAM wParam, LPARAM lParam) -> LRESULT {
            if (nCode == HC_ACTION) {
                const CWPSTRUCT* cwp = (const CWPSTRUCT*)lParam;
                if (cwp->message == runFromWindowThreadRegisteredMsg) {
                    RUN_FROM_WINDOW_THREAD_PARAM* param =
                        (RUN_FROM_WINDOW_THREAD_PARAM*)cwp->lParam;
                    param->proc(param->procParam);
                }
            }
            return CallNextHookEx(nullptr, nCode, wParam, lParam);
        },
        nullptr, dwThreadId);
    if (!hook) {
        return false;
    }

    RUN_FROM_WINDOW_THREAD_PARAM param{proc, procParam};
    SendMessage(hWnd, runFromWindowThreadRegisteredMsg, 0, (LPARAM)&param);
    UnhookWindowsHookEx(hook);
    return true;
}

void LoadSettings() {
    PCWSTR pos = Wh_GetStringSetting(L"imePosition");
    g_settings.imePosition = ImePosition::Default;
    if (pos) {
        if (wcscmp(pos, L"leftOfChevron") == 0) {
            g_settings.imePosition = ImePosition::LeftOfChevron;
        }
        Wh_FreeStringSetting(pos);
    }

    g_settings.imeIconWidth = Wh_GetIntSetting(L"imeIconWidth");
    g_settings.imeMarginLeft = Wh_GetIntSetting(L"imeMarginLeft");
    g_settings.imeMarginRight = Wh_GetIntSetting(L"imeMarginRight");
    g_settings.imeLangTopOffset = Wh_GetIntSetting(L"imeLangTopOffset");
    g_settings.lockTwoIconWidth = Wh_GetIntSetting(L"lockTwoIconWidth") != 0;

    PCWSTR align = Wh_GetStringSetting(L"lockedWidthAlignment");
    g_settings.lockedWidthAlignment = HorizontalAlignment::Center;
    if (align) {
        if (wcscmp(align, L"right") == 0) {
            g_settings.lockedWidthAlignment = HorizontalAlignment::Right;
        } else if (wcscmp(align, L"left") == 0) {
            g_settings.lockedWidthAlignment = HorizontalAlignment::Left;
        }
        Wh_FreeStringSetting(align);
    }
}

void ApplyAll(bool restore) {
    HWND hTaskbarWnd = FindCurrentProcessTaskbarWnd();
    if (!hTaskbarWnd) {
        return;
    }

    RunFromWindowThread(
        hTaskbarWnd,
        [](void* pParam) {
            bool restore = *(bool*)pParam;

            if (restore && g_autoRevokerList) {
                g_autoRevokerList->clear();
            }

            UnregisterVisibilityCallbacks();
            RestoreWidths();
            RestoreMargins();

            EnumThreadWindows(
                GetCurrentThreadId(),
                [](HWND hWnd, LPARAM lParam) -> BOOL {
                    bool restore = *(bool*)lParam;
                    WCHAR className[32];
                    if (!GetClassName(hWnd, className, ARRAYSIZE(className))) {
                        return TRUE;
                    }

                    XamlRoot xamlRoot = nullptr;
                    if (_wcsicmp(className, L"Shell_TrayWnd") == 0) {
                        xamlRoot = GetTaskbarXamlRoot(hWnd);
                    } else if (_wcsicmp(className, L"Shell_SecondaryTrayWnd") ==
                               0) {
                        xamlRoot = GetSecondaryTaskbarXamlRoot(hWnd);
                    } else {
                        return TRUE;
                    }

                    if (xamlRoot) {
                        ApplyToXamlRoot(xamlRoot, restore);
                    }
                    return TRUE;
                },
                (LPARAM)&restore);

            if (restore) {
                g_autoRevokerList.reset();
                g_savedGridStates.reset();
                g_savedPanelStates.reset();
                g_savedMarginStates.reset();
                g_savedWidthStates.reset();
                g_visibilityCallbacks.reset();
            }
        },
        &restore);
}

VS_FIXEDFILEINFO* GetModuleVersionInfo(HMODULE hModule, UINT* puPtrLen) {
    void* pFixedFileInfo = nullptr;
    UINT uPtrLen = 0;

    HRSRC hResource =
        FindResource(hModule, MAKEINTRESOURCE(VS_VERSION_INFO), RT_VERSION);
    if (hResource) {
        HGLOBAL hGlobal = LoadResource(hModule, hResource);
        if (hGlobal) {
            void* pData = LockResource(hGlobal);
            if (pData) {
                if (!VerQueryValue(pData, L"\\", &pFixedFileInfo, &uPtrLen) ||
                    uPtrLen == 0) {
                    pFixedFileInfo = nullptr;
                    uPtrLen = 0;
                }
            }
        }
    }

    if (puPtrLen) {
        *puPtrLen = uPtrLen;
    }

    return (VS_FIXEDFILEINFO*)pFixedFileInfo;
}

HMODULE GetSystemTrayModuleHandle() {
    HMODULE module = GetModuleHandle(L"SystemTray.dll");
    if (!module) {
        module = GetModuleHandle(L"Taskbar.View.dll");
        if (module) {
            VS_FIXEDFILEINFO* fixedFileInfo =
                GetModuleVersionInfo(module, nullptr);
            WORD moduleMajor =
                fixedFileInfo ? HIWORD(fixedFileInfo->dwFileVersionMS) : 0;
            if (!moduleMajor || moduleMajor >= 2604) {
                module = nullptr;
            }
        }
    }
    if (!module) {
        module = GetModuleHandle(L"ExplorerExtensions.dll");
    }
    return module;
}

bool HookSystemTraySymbols(HMODULE module) {
    WindhawkUtils::SYMBOL_HOOK symbolHooks[] = {
        {
            {LR"(public: __cdecl winrt::SystemTray::implementation::IconView::IconView(void))"},
            &IconView_IconView_Original,
            IconView_IconView_Hook,
        },
    };

    return HookSymbols(module, symbolHooks, ARRAYSIZE(symbolHooks));
}

void HandleLoadedModuleIfSystemTray(HMODULE module, LPCWSTR lpLibFileName) {
    if (!g_systemTrayModuleHooked && GetSystemTrayModuleHandle() == module &&
        !g_systemTrayModuleHooked.exchange(true)) {
        if (HookSystemTraySymbols(module)) {
            Wh_ApplyHookOperations();
        }
    }
}

using LoadLibraryExW_t = decltype(&LoadLibraryExW);
LoadLibraryExW_t LoadLibraryExW_Original;
HMODULE WINAPI LoadLibraryExW_Hook(LPCWSTR lpLibFileName,
                                   HANDLE hFile,
                                   DWORD dwFlags) {
    HMODULE module = LoadLibraryExW_Original(lpLibFileName, hFile, dwFlags);
    if (module) {
        HandleLoadedModuleIfSystemTray(module, lpLibFileName);
    }
    return module;
}

bool HookTaskbarDllSymbols() {
    HMODULE module =
        LoadLibraryEx(L"taskbar.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module) {
        return false;
    }

    WindhawkUtils::SYMBOL_HOOK taskbarDllHooks[] = {
        {
            {LR"(const CTaskBand::`vftable'{for `ITaskListWndSite'})"},
            &CTaskBand_ITaskListWndSite_vftable,
        },
        {
            {LR"(const CSecondaryTaskBand::`vftable'{for `ITaskListWndSite'})"},
            &CSecondaryTaskBand_ITaskListWndSite_vftable,
        },
        {
            {LR"(public: virtual class std::shared_ptr<class TaskbarHost> __cdecl CTaskBand::GetTaskbarHost(void)const )"},
            &CTaskBand_GetTaskbarHost_Original,
        },
        {
            {LR"(public: int __cdecl TaskbarHost::FrameHeight(void)const )"},
            &TaskbarHost_FrameHeight_Original,
        },
        {
            {LR"(public: virtual class std::shared_ptr<class TaskbarHost> __cdecl CSecondaryTaskBand::GetTaskbarHost(void)const )"},
            &CSecondaryTaskBand_GetTaskbarHost_Original,
        },
        {
            {LR"(public: void __cdecl std::_Ref_count_base::_Decref(void))"},
            &std__Ref_count_base__Decref_Original,
        },
    };

    return HookSymbols(module, taskbarDllHooks, ARRAYSIZE(taskbarDllHooks));
}

BOOL Wh_ModInit() {
    LoadSettings();

    if (HMODULE systemTrayModule = GetSystemTrayModuleHandle()) {
        g_systemTrayModuleHooked = true;
        if (!HookSystemTraySymbols(systemTrayModule)) {
            return FALSE;
        }
    } else {
        HMODULE kernelBaseModule = GetModuleHandle(L"kernelbase.dll");
        auto pKernelBaseLoadLibraryExW =
            (decltype(&LoadLibraryExW))GetProcAddress(kernelBaseModule,
                                                      "LoadLibraryExW");
        WindhawkUtils::SetFunctionHook(pKernelBaseLoadLibraryExW,
                                       LoadLibraryExW_Hook,
                                       &LoadLibraryExW_Original);
    }

    if (!HookTaskbarDllSymbols()) {
        return FALSE;
    }

    return TRUE;
}

void Wh_ModAfterInit() {
    if (!g_systemTrayModuleHooked) {
        if (HMODULE systemTrayModule = GetSystemTrayModuleHandle()) {
            if (!g_systemTrayModuleHooked.exchange(true)) {
                if (HookSystemTraySymbols(systemTrayModule)) {
                    Wh_ApplyHookOperations();
                }
            }
        }
    }

    ApplyAll(false);
}

void Wh_ModBeforeUninit() {
    g_unloading = true;
    ApplyAll(true);
}

void Wh_ModUninit() {}

void Wh_ModSettingsChanged() {
    LoadSettings();
    ApplyAll(false);
}
