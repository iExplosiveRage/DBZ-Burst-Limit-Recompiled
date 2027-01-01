#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <windows.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/rex_app.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/overlay/achievement_notification.h>
#include <rex/ui/overlay/overlay_text.h>
#include <rex/ui/overlay/quick_menu.h>

#include "burstlimit_buttonmap.h"
#include "burstlimit_menuart.h"
#include "burstlimit_texpack.h"

// burstlimit_patches.cpp
void BurstLimitApplyPostEffectSettings();
void BurstLimitGraphicsPresetReady();
// burstlimit_branding.cpp
void BurstLimitBrandingSetup(const std::filesystem::path& game_data_root);
// burstlimit_buttons.cpp
void BurstLimitButtonsSetup(const std::filesystem::path& game_data_root);
// burstlimit_online.cpp
void BurstLimitOnlineSetup();
void BurstLimitOnlineConnectEarly();
// burstlimit_rb2.cpp (v0.8.1): settings migration, 1 ms timer period
void BurstLimitSettingsMigrate(const std::filesystem::path& config_path);
void BurstLimitTimerPeriodSetup();
// burstlimit_online_rules.cpp: the Player Match room rules menu (host) / panel (guest).
std::unique_ptr<rex::ui::ImGuiDialog> BurstLimitCreateOnlineRules(
    rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate_drawer,
    const std::filesystem::path& game_data_root, const std::filesystem::path& config_path,
    std::function<void(std::function<void()>)> defer);
// burstlimit_saves.cpp
void BurstLimitSavesSetup(const std::filesystem::path& exe_directory,
                          const std::filesystem::path& user_data_root);
void BurstLimitSavesMenu(rex::ui::QuickMenuConfig& menu);
// GAME tab "Unlock everything" (the unlocks of a 100% save, records kept).
void BurstLimitUnlockMenu(rex::ui::QuickMenuSection& section);
std::unique_ptr<rex::ui::ImGuiDialog> BurstLimitCreateOnlineNotice(rex::ui::ImGuiDrawer* drawer);
// burstlimit_exit.cpp: "Exit Game" (main menu entry, GAME tab item).
void BurstLimitSetExitHandler(std::function<void()> handler);
void BurstLimitExitMenu(rex::ui::QuickMenuSection& section);
// burstlimit_ranked.cpp: Ranked Match / leaderboard overlay, menu, identity folder.
std::unique_ptr<rex::ui::ImGuiDialog> BurstLimitCreateRankedOverlay(rex::ui::ImGuiDrawer* drawer);
void BurstLimitRankedMenu(rex::ui::QuickMenuConfig& menu);
void BurstLimitRankedSetup(const std::filesystem::path& user_data_root);
// burstlimit_forms.cpp
std::unique_ptr<rex::ui::ImGuiDialog> BurstLimitCreateStartFormTags(
    rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate_drawer,
    const std::filesystem::path& game_data_root);
// burstlimit_training.cpp: Training+ (offline Training options panel, recording, info panels).
void BurstLimitTrainingSetup(const std::filesystem::path& user_data_root);
std::unique_ptr<rex::ui::ImGuiDialog> BurstLimitCreateTrainingPanel(
    rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate_drawer,
    std::function<void(std::function<void()>)> defer);
// burstlimit_mods.cpp
void BurstLimitModsSetup(const std::filesystem::path& exe_directory,
                         const std::filesystem::path& game_data_root);
std::unique_ptr<rex::ui::ImGuiDialog> BurstLimitCreateModsPanel(
    rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate_drawer,
    const std::filesystem::path& game_data_root,
    std::function<void(std::function<void()>)> defer);
// burstlimit_buttonscreen.cpp: "Controller", what each button does in a fight.
std::unique_ptr<rex::ui::ImGuiDialog> BurstLimitCreateButtonScreen(
    rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate_drawer,
    std::function<void(std::function<void()>)> defer);
// burstlimit_launcher.cpp
bool BurstLimitStartScreenEnabled();
std::unique_ptr<rex::ui::ImGuiDialog> BurstLimitCreateStartScreen(
    rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate_drawer,
    const std::filesystem::path& game_data_root, std::function<void()> play,
    std::function<void(std::function<void()>)> defer, std::function<void()> settings,
    const std::filesystem::path& config);
// burstlimit_discord.cpp
void BurstLimitDiscordSetup();
// burstlimit_menusound.cpp: the game's menu sounds (0 move, 1 confirm, 2 back,
// 3 not possible, 4 start the game, 5 a menu opens, 6 it closes).
void BurstLimitMenuSoundsSetup(const std::filesystem::path& game_data_root);
void BurstLimitPlayMenuSound(int sound);
// Removes the files a self-update replaced (*.old next to the exe).
void BurstLimitUpdateCleanup(const std::filesystem::path& exe_directory);
// burstlimit_install.cpp
std::unique_ptr<rex::ui::ImGuiDialog> BurstLimitCreateInstaller(
    rex::ui::ImGuiDrawer* drawer, const std::filesystem::path& target,
    std::function<void(std::filesystem::path)> done,
    std::function<void(std::function<void()>)> defer);

// burstlimit_achievements.cpp: the achievement popup (game style + chime) and
// its F1 > GAME settings / list.
std::unique_ptr<rex::ui::AchievementNotificationDialog> BurstLimitCreateAchievementToast(
    rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate_drawer);
void BurstLimitAchievementsMenu(rex::ui::QuickMenuSection& section);
// burstlimit_netinput.cpp: F5 / F6 in an online match.
void BurstLimitOnlineDelayStep(int step);

// The F7 achievements window in the popup's style (it has the controllers
// while open), and F7 / its debug command opening or closing it.
std::unique_ptr<rex::ui::ImGuiDialog> BurstLimitCreateAchievementsWindow(
    rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate_drawer,
    std::function<void(std::function<void()>)> defer);
void BurstLimitToggleAchievementsWindow();

class BurstlimitApp : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;

  static std::unique_ptr<rex::ui::WindowedApp> Create(
      rex::ui::WindowedAppContext& ctx) {
    return std::unique_ptr<BurstlimitApp>(
        new BurstlimitApp(ctx, "burstlimit", PPCImageConfig));
  }

  // Burst Limit only ships with the Xenos (D3D12) renderer, so use it when no
  // gpu_plugin was configured instead of starting headless.
  void OnPreSetup(rex::RuntimeConfig& config) override {
    if (config.gpu_plugin.empty()) {
      config.gpu_plugin = "xenos";
    }
    // v0.8.1: one-time settings migration (online_input_delay "4" -> "auto") and the 1 ms timer period.
    BurstLimitSettingsMigrate(ExeDirectory() / L"burstlimit.toml");
    BurstLimitTimerPeriodSetup();
    BurstLimitApplyPostEffectSettings();
    EarlySetup(game_data_root());
    // "Online" instead of "Xbox LIVE": the title art is made in the background.
    BurstLimitBrandingSetup(game_data_root());
    // The button icons of the controller in use (PlayStation / Switch).
    BurstLimitButtonsSetup(game_data_root());
    // Save export / import in the settings menu.
    BurstLimitSavesSetup(ExeDirectory(), user_data_root());
    // The online identity (Ranked Match) lives in the user data folder.
    BurstLimitRankedSetup(user_data_root());
    // Training+ settings and recordings live in the user data folder.
    BurstLimitTrainingSetup(user_data_root());
    // Lobby mode: start connecting to the online lobby in the background.
    BurstLimitOnlineConnectEarly();
  }

  // The start form tags of the character select (burstlimit_forms.cpp), and
  // the keyboard keys for the free camera (rebindable in the settings menu).
  void OnCreateDialogs(rex::ui::ImGuiDrawer* drawer) override {
    BurstLimitGraphicsPresetReady();
    start_form_tags_ = BurstLimitCreateStartFormTags(drawer, immediate_drawer(), game_data_root());
    online_notice_ = BurstLimitCreateOnlineNotice(drawer);
    online_rules_ = BurstLimitCreateOnlineRules(
        drawer, immediate_drawer(), game_data_root(), ExeDirectory() / L"burstlimit.toml",
        [this](std::function<void()> function) {
          app_context().CallInUIThreadDeferred(std::move(function));
        });
    ranked_overlay_ = BurstLimitCreateRankedOverlay(drawer);
    mods_panel_ = BurstLimitCreateModsPanel(
        drawer, immediate_drawer(), game_data_root(),
        [this](std::function<void()> function) {
          app_context().CallInUIThreadDeferred(std::move(function));
        });
    // "Exit Game" closes the window like its close button (UI thread).
    BurstLimitSetExitHandler([this] {
      app_context().CallInUIThreadDeferred([this] {
        if (window()) {
          window()->RequestClose();
        }
      });
    });
    training_panel_ = BurstLimitCreateTrainingPanel(
        drawer, immediate_drawer(), [this](std::function<void()> function) {
          app_context().CallInUIThreadDeferred(std::move(function));
        });
    // After the Training panels, to be drawn over them.
    button_screen_ = BurstLimitCreateButtonScreen(
        drawer, immediate_drawer(), [this](std::function<void()> function) {
          app_context().CallInUIThreadDeferred(std::move(function));
        });
    achievements_window_ = BurstLimitCreateAchievementsWindow(
        drawer, immediate_drawer(), [this](std::function<void()> function) {
          app_context().CallInUIThreadDeferred(std::move(function));
        });
    rex::ui::RegisterBind("bind_free_camera", "Insert", "Free camera on/off", [] {
      rex::cvar::SetFlagByName(
          "free_camera", rex::cvar::Query<bool>("free_camera") ? "false" : "true");
    });
    rex::ui::RegisterBind("bind_freeze_game", "Numpad0", "Freeze game on/off", [] {
      rex::cvar::SetFlagByName(
          "freeze_game", rex::cvar::Query<bool>("freeze_game") ? "false" : "true");
    });
    rex::ui::RegisterBind("bind_online_delay_down", "F5",
                          "Online match: lower the input delay (both players)",
                          [] { BurstLimitOnlineDelayStep(-1); });
    rex::ui::RegisterBind("bind_online_delay_up", "F6",
                          "Online match: raise the input delay (both players)",
                          [] { BurstLimitOnlineDelayStep(1); });
  }

  // Before the game's files are mounted (the mods change what the guest
  // reads) and before the online version string is made (it names them).
  // Once: the start screen needs the version string (for the lobby's rooms).
  void EarlySetup(const std::filesystem::path& game_data_root) {
    if (early_setup_done_) {
      return;
    }
    early_setup_done_ = true;
    // The game's menu art for the start screen and the settings menu.
    BurstLimitSharedMenuArt(game_data_root);
    BurstLimitUpdateCleanup(ExeDirectory());
    BurstLimitDiscordSetup();
    BurstLimitMenuSoundsSetup(game_data_root);
    BurstLimitModsSetup(ExeDirectory(), game_data_root);
    BurstLimitOnlineSetup();
  }

  // No game files yet (first start): ask for the disc image and copy its
  // files next to the exe (burstlimit_install.cpp), then start. With them, the
  // start screen (burstlimit_launcher.cpp) first, unless it's turned off.
  std::optional<rex::PathConfig> OnFinalizePaths(
      const rex::PathConfig& defaults, std::function<void(rex::PathConfig)> resume) override {
    if (!imgui_drawer()) {
      return defaults;
    }
    if (!defaults.game_data_root.empty()) {
      if (!BurstLimitStartScreenEnabled()) {
        return defaults;
      }
      EarlySetup(defaults.game_data_root);
      // The settings menu's save export / import works from the start screen.
      BurstLimitSavesSetup(ExeDirectory(), defaults.user_data_root);
      BurstLimitRankedSetup(defaults.user_data_root);
      BurstLimitOnlineConnectEarly();
      start_screen_ = BurstLimitCreateStartScreen(
          imgui_drawer(), immediate_drawer(), defaults.game_data_root,
          [this, defaults, resume] {
            start_screen_.reset();
            resume(defaults);
          },
          [this](std::function<void()> function) {
            app_context().CallInUIThreadDeferred(std::move(function));
          },
          [this] { ToggleQuickMenu(); }, ExeDirectory() / L"burstlimit.toml");
      return std::nullopt;
    }
    installer_ = BurstLimitCreateInstaller(
        imgui_drawer(), ExeDirectory() / L"game_data_root",
        [this, defaults, resume](std::filesystem::path root) {
          rex::PathConfig paths = defaults;
          paths.game_data_root = std::move(root);
          installer_.reset();
          resume(paths);
        },
        [this](std::function<void()> function) {
          app_context().CallInUIThreadDeferred(std::move(function));
        });
    return std::nullopt;
  }

  // F7 (bind_achievements): the game-styled achievements window instead of
  // the SDK's list. The window is ours (achievements_window_, made with the
  // dialogs), so this only opens or closes it and leaves the SDK nothing to
  // keep - every F7 comes back here.
  std::unique_ptr<rex::ui::ImGuiDialog> CreateAchievementsOverlay() override {
    BurstLimitToggleAchievementsWindow();
    return nullptr;
  }

  // Achievement unlocks: the game-styled popup instead of the SDK's.
  std::unique_ptr<rex::ui::AchievementNotificationDialog> CreateAchievementNotificationDialog()
      override {
    if (!imgui_drawer() || !immediate_drawer()) {
      return nullptr;
    }
    return BurstLimitCreateAchievementToast(imgui_drawer(), immediate_drawer());
  }

  void OnShutdown() override {
    BurstLimitSetExitHandler(nullptr);
    rex::ui::UnregisterBind("bind_free_camera");
    rex::ui::UnregisterBind("bind_freeze_game");
    start_form_tags_.reset();
    online_notice_.reset();
    online_rules_.reset();
    ranked_overlay_.reset();
    mods_panel_.reset();
    button_screen_.reset();
    training_panel_.reset();
    achievements_window_.reset();
    installer_.reset();
    start_screen_.reset();
  }

  // The settings menu (F1 or Back + Start on the controller).
  void OnConfigureQuickMenu(rex::ui::QuickMenuConfig& menu) override {
    using Item = rex::ui::QuickMenuItem;
    using Choices = std::vector<std::pair<std::string, std::string>>;
    auto toggle = [](std::string label, std::string cvar, std::string help) {
      Item item;
      item.kind = Item::Kind::kToggle;
      item.label = std::move(label);
      item.cvar = std::move(cvar);
      item.help = std::move(help);
      return item;
    };
    auto choice = [](std::string label, std::string cvar, Choices choices, std::string help) {
      Item item;
      item.kind = Item::Kind::kChoice;
      item.label = std::move(label);
      item.cvar = std::move(cvar);
      item.choices = std::move(choices);
      item.help = std::move(help);
      return item;
    };
    auto key = [](std::string label, std::string cvar, std::string help) {
      Item item;
      item.kind = Item::Kind::kKey;
      item.label = std::move(label);
      item.cvar = std::move(cvar);
      item.help = std::move(help);
      return item;
    };
    auto number = [](std::string label, std::string cvar, double min, double max, double step,
                     std::string help) {
      Item item;
      item.kind = Item::Kind::kNumber;
      item.label = std::move(label);
      item.cvar = std::move(cvar);
      item.min = min;
      item.max = max;
      item.step = step;
      item.help = std::move(help);
      return item;
    };
    const std::vector<std::string> fsr_effects = {"fsr", "fsr2", "fsr3"};

    menu.title = "RECOMP SETTINGS";
    // The game's own look: its menu font, its main menu box with the Options
    // panels' black bars and its buttons (BurstLimitMenuArt), once read from
    // the game's files.
    auto art = [this]() -> BurstLimitMenuArt* {
      BurstLimitMenuArt* shared = BurstLimitSharedMenuArt();
      return shared && shared->Ready(immediate_drawer()) ? shared : nullptr;
    };
    menu.art.panel = [art](ImDrawList* draw_list, float x0, float y0, float x1, float y1,
                           float header_bottom, float footer_top, float scale, float alpha) {
      if (BurstLimitMenuArt* a = art()) {
        a->Panel(draw_list, ImVec2(x0, y0), ImVec2(x1, y1), header_bottom, footer_top, scale,
                 alpha);
      } else {
        // No game files yet (the installer): the same look, drawn plainly.
        auto fade = [alpha](int r, int g, int b, int a) {
          return IM_COL32(r, g, b, int(float(a) * alpha));
        };
        const float radius = 14.0f * scale;
        draw_list->AddRectFilledMultiColor(ImVec2(x0, header_bottom), ImVec2(x1, footer_top),
                                           fade(16, 6, 10, 250), fade(16, 6, 10, 250),
                                           fade(64, 10, 98, 250), fade(64, 10, 98, 250));
        draw_list->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, header_bottom), fade(0, 0, 0, 255),
                                 radius, ImDrawFlags_RoundCornersTop);
        draw_list->AddRectFilled(ImVec2(x0, footer_top), ImVec2(x1, y1), fade(0, 0, 0, 255),
                                 radius, ImDrawFlags_RoundCornersBottom);
        draw_list->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), fade(194, 180, 142, 255), radius, 0,
                           3.0f * scale);
      }
    };
    menu.art.text = [art](ImDrawList* draw_list, float size, float x, float y, uint32_t color,
                          std::string_view text) -> float {
      if (BurstLimitMenuArt* a = art()) {
        return a->Text(draw_list, ImVec2(x, y), size, text, color);
      }
      // Until the game's font is read: the overlay font, as big.
      const float overlay = size / 1.18f;
      if (draw_list) {
        rex::ui::overlay_text::Draw(draw_list, overlay, ImVec2(x, y), color, text);
      }
      return rex::ui::overlay_text::Measure(overlay, text).x;
    };
    menu.art.button = [art](ImDrawList* draw_list, int face, float x, float y, float radius,
                            float alpha) {
      static constexpr int kIcons[4] = {BurstLimitMenuArt::kButtonA, BurstLimitMenuArt::kButtonB,
                                        BurstLimitMenuArt::kButtonX, BurstLimitMenuArt::kButtonY};
      BurstLimitMenuArt* a = art();
      if (!a || face < 0 || face > 3 || !a->Window(kIcons[face])) {
        return false;
      }
      const float size = radius * 2.3f;
      a->Icon(draw_list, kIcons[face], ImVec2(x - size * 0.5f, y - size * 0.5f), size,
              IM_COL32(255, 255, 255, int(255.0f * alpha)));
      return true;
    };
    menu.sound = [](rex::ui::QuickMenuSound sound) {
      switch (sound) {
        case rex::ui::QuickMenuSound::kOpen: BurstLimitPlayMenuSound(5); break;
        case rex::ui::QuickMenuSound::kClose: BurstLimitPlayMenuSound(6); break;
        case rex::ui::QuickMenuSound::kMove: BurstLimitPlayMenuSound(0); break;
        case rex::ui::QuickMenuSound::kChange: BurstLimitPlayMenuSound(1); break;
      }
    };
    // The game's own menus' look (like the start screen and the installer):
    // a purple panel with a cream border, yellow titles, a lavender selection.
    rex::ui::QuickMenuTheme& theme = menu.theme;
    theme.panel_top = {92, 52, 140, 245};
    theme.panel_bottom = {40, 14, 72, 245};
    theme.border = {232, 222, 196, 230};
    theme.border_width = 3.0f;
    theme.rounding = 16.0f;
    theme.title = {255, 214, 60};
    theme.status = {190, 172, 216};
    theme.tab = {190, 172, 216};
    theme.tab_active = {255, 255, 255};
    theme.tab_underline = {255, 214, 60};
    theme.chip = {120, 80, 190};
    theme.chip_text = {240, 236, 248};
    theme.divider = {194, 180, 142, 90};
    theme.row = {150, 120, 214, 255};  // the game's highlight
    theme.row_end = {54, 9, 85, 120};
    theme.row_accent = {0, 0, 0, 0};
    theme.row_rounding = 0.0f;
    theme.label = {255, 255, 255};
    theme.label_selected = {255, 255, 255};
    theme.value = {255, 214, 60};
    theme.value_selected = {255, 255, 255};
    theme.switch_on = {255, 180, 30};
    theme.switch_off = {24, 6, 42};
    theme.knob = {250, 246, 236};
    theme.cap = {70, 36, 104};
    theme.cap_selected = {255, 214, 60, 230};
    theme.cap_selected_text = {40, 10, 60};
    theme.help = {214, 202, 232};
    theme.highlight = {255, 214, 60};
    theme.warning = {255, 130, 110};
    theme.faint = {160, 136, 196};
    theme.text_shadow = {20, 4, 36, 200};
    theme.title_outline = {0, 0, 0, 0};  // the game's font has its outline
    theme.header = {0, 0, 0, 0};  // the game's black bar (art.panel)
    theme.header_line = {0, 0, 0, 0};
    theme.tab_pill = {150, 120, 214, 255};
    theme.tab_pill_text = {255, 255, 255};
    theme.list_background = {0, 0, 0, 0};
    theme.row_outline = {0, 0, 0, 0};

    rex::ui::QuickMenuSection& display = menu.sections.emplace_back();
    display.title = "DISPLAY";
    display.items.push_back(toggle("Fullscreen", "fullscreen", "Borderless fullscreen."));
    Item& window_size = display.items.emplace_back(choice(
        "Window size", "window_size",
        {{"", "Default"}, {"512x448", "512x448"}, {"640x480", "640x480"}, {"800x600", "800x600"},
         {"1024x768", "1024x768"}, {"1024x896", "1024x896"}, {"1280x720", "1280x720"},
         {"1600x900", "1600x900"}, {"1920x1080", "1920x1080"}, {"2560x1440", "2560x1440"}},
        "The window's size when Fullscreen is off. Applies right away."));
    window_size.shown_if_cvar = "fullscreen";
    window_size.shown_if_values = {"false"};
    display.items.push_back(toggle(
        "Keep aspect ratio", "present_letterbox",
        "On: black bars when the window or screen isn't the picture's shape (16:9, or the "
        "Aspect ratio below). Off: the picture is stretched to fill it (for example a 4:3 "
        "screen)."));
    display.items.push_back(choice(
        "Aspect ratio", "aspect_ratio",
        {{"16:9", "16:9 (original)"}, {"21:9", "21:9 ultrawide"}, {"32:9", "32:9 super ultrawide"},
         {"auto", "Fit the window / screen"}},
        "The picture's shape. Wider ones show more of the fight to the sides (the view isn't "
        "stretched or cut); the menus, the HUD and the movies keep their 16:9 shape. Fit the "
        "window: as wide as the window or screen (at least 16:9)."));
    Item& wide_hud = display.items.emplace_back(choice(
        "Wide HUD", "widescreen_hud",
        {{"edges", "Life bars at the edges"}, {"center", "All in the middle 16:9"}},
        "Where the battle HUD goes in a wider picture."));
    wide_hud.shown_if_cvar = "aspect_ratio";
    wide_hud.shown_if_values = {"21:9", "32:9", "auto"};
    display.items.push_back(toggle(
        "HUD", "show_hud",
        "Off hides the fight's HUD (life and Ki gauges, portraits, prompts) during play, like "
        "the free camera does. The pause menu still shows."));
    display.items.push_back(choice(
        "Graphics preset", "graphics_preset",
        {{"custom", "Custom"},
         {"low_end", "Low-end PC (960x540)"},
         {"lowest", "Lowest (640x360)"}},
        "For laptops and weak GPUs, everything at once: the 1280x720 Resolution drawn at "
        "960x540 or 640x360 (Lower resolution), NVIDIA DLSS / AMD FSR and the picture filters "
        "off, the blur EFFECTS off, at most 60 FPS. Changing one of those afterwards shows "
        "Custom again."));
    // By the height (any resolution in the native renderer); the whole scale
    // follows it (burstlimit_patches.cpp), a wider picture raises the X scale
    // with it (burstlimit_widescreen.cpp).
    display.items.push_back(choice(
        "Resolution", "draw_resolution_height",
        {{"720", "1280x720 (720p)"},
         {"1080", "1920x1080 (1080p)"},
         {"1440", "2560x1440 (1440p)"},
         {"2160", "3840x2160 (4K)"},
         {"2880", "5120x2880 (5K)"},
         {"3240", "5760x3240 (6K)"},
         {"4320", "7680x4320 (8K)"}},
        "The resolution the game renders at, or that NVIDIA DLSS / AMD FSR (GRAPHICS) upscale "
        "to (its height - a wider picture renders wider too). Higher is sharper but needs a "
        "faster GPU; 6K and 8K need a lot of video memory. 1080p and 6K: Native renderer only - "
        "the Emulated renderer renders whole steps of 720p, so it draws them at 2560x1440 and "
        "6400x3600."));
    // Below 1280x720 (draw_resolution_percent): only at the 1x Resolution.
    Item& low_resolution = display.items.emplace_back(choice(
        "Lower resolution", "draw_resolution_percent",
        {{"100", "Off"}, {"75", "960x540 (75%)"}, {"50", "640x360 (50%)"}},
        "For slow PCs: renders the game below 1280x720 and stretches it to the window, for more "
        "FPS on a weak GPU (the picture gets softer). Off while NVIDIA DLSS or AMD FSR (GRAPHICS) "
        "is on."));
    low_resolution.shown_if_cvar = "draw_resolution_scale_x";
    low_resolution.shown_if_values = {"1"};
    display.items.push_back(choice(
        "Frame rate", "frame_rate",
        {{"30", "30 FPS"},
         {"60", "60 FPS"},
         {"120", "120 FPS"},
         {"144", "144 FPS"},
         {"display", "Monitor refresh rate"},
         {"unlocked", "Unlocked"}},
        "The most frames per second the game runs at. 30 is the original. Above 60 needs a "
        "monitor with a high refresh rate to see the difference. For the smoothest motion pick "
        "your monitor's refresh rate (or a half of it), or 'Monitor refresh rate'."));
    display.items.push_back(toggle(
        "VSync", "present_vsync",
        "On: every frame is shown whole from the monitor's next refresh, one per refresh, and a "
        "frame rate that fits the refresh rate is locked to it - even motion, no tearing "
        "(G-Sync / FreeSync still work). Off: frames are shown at once (a little less "
        "latency, tearing)."));
    display.items.push_back(toggle(
        "Show FPS", "debug_overlay",
        "Frame rate, frame time, render resolution and upscaler in a corner (F3)."));
    Item& fps_position = display.items.emplace_back(choice(
        "FPS position", "debug_overlay_position",
        {{"top-left", "Top left"},
         {"top-right", "Top right"},
         {"bottom-left", "Bottom left"},
         {"bottom-right", "Bottom right"}},
        "Which corner the frame rate panel sits in."));
    fps_position.shown_if_cvar = "debug_overlay";
    fps_position.shown_if_values = {"true"};
    display.items.push_back(choice(
        "Renderer", "gpu_native_renderer", {{"false", "Emulated"}, {"true", "Native"}},
        "How the game's drawing reaches your GPU. Native is the new, faster renderer: it draws "
        "with the PC's graphics API right at the game's own drawing calls instead of through an "
        "emulated Xbox 360 GPU (more FPS with a high or unlocked frame rate, most on CPUs with "
        "few cores). Emulated is the classic path - use it if something looks wrong. Applies "
        "after restarting the game."));
    Item& render_path = display.items.emplace_back(choice(
        "Render path", "render_target_path_d3d12",
        {{"", "Auto (fast)"}, {"rov", "Compatibility (ROV)"}},
        "How the GPU draws the game. Use Compatibility only if the picture looks broken (for "
        "example on old Intel graphics drivers) - it is much slower. Applies after a restart."));
    // The native renderer always draws the fast way (both rows are for the
    // next start).
    render_path.shown_if_cvar = "gpu_native_renderer";
    render_path.shown_if_values = {"false"};

    rex::ui::QuickMenuSection& graphics = menu.sections.emplace_back();
    graphics.title = "GRAPHICS";
    graphics.items.push_back(choice(
        "NVIDIA DLSS", "dlss_mode",
        {{"off", "Off"},
         {"dlaa", "DLAA"},
         {"quality", "Quality"},
         {"balanced", "Balanced"},
         {"performance", "Performance"},
         {"ultra_performance", "Ultra Performance"}},
        "NVIDIA's AI anti-aliasing and upscaling for the 3D scene (RTX GPUs). DLAA keeps the "
        "Resolution (DISPLAY); Quality to Ultra Performance render below it and upscale the "
        "scene to it, for more FPS, with the HUD drawn at the full resolution. Native renderer: "
        "at NVIDIA's own ratio of any Resolution, like a PC game - Quality 66.7%, Balanced 58%, "
        "Performance 50%, Ultra Performance 33.3%, in steps of 5% of a whole scale of 720p (4K "
        "Balanced renders at 2176x1224, 1440p Quality at 1664x936). Emulated "
        "renderer: only whole steps of 720p (at 4K, Quality to Performance render at 2560x1440)."));
    Item& dlss_preset = graphics.items.emplace_back(choice(
        "DLSS model", "dlss_preset", {{"k", "K"}, {"l", "L"}, {"m", "M"}},
        "NVIDIA's DLSS models. M is sharper and more stable than K; L is like M but slower "
        "(NVIDIA's choice for Ultra Performance)."));
    dlss_preset.shown_if_cvar = "dlss_mode";
    dlss_preset.shown_if_values = {"dlaa", "quality", "balanced", "performance",
                                   "ultra_performance"};
    graphics.items.push_back(choice(
        "AMD FSR", "fsr_mode",
        {{"off", "Off"},
         {"native_aa", "Native AA"},
         {"quality", "Quality"},
         {"balanced", "Balanced"},
         {"performance", "Performance"},
         {"ultra_performance", "Ultra Performance"}},
        "AMD's anti-aliasing and upscaling for the 3D scene, like NVIDIA DLSS (turning one on "
        "turns the other off): FSR 4 on AMD RX 9000 and RX 7000 GPUs, FSR 3.1.5 on any other. "
        "Native AA keeps the Resolution (DISPLAY); Quality to Ultra Performance render below it "
        "and upscale the scene to it, for more FPS, with the HUD drawn at the full resolution. "
        "Native renderer: at AMD's own ratio of any Resolution (Quality 67%, Balanced 59%, "
        "Performance 50%, Ultra Performance 33%, in steps like DLSS's). Emulated renderer: only "
        "whole steps of 720p."));
    Item& fsr_scene_sharpness = graphics.items.emplace_back(
        number("FSR sharpness", "fsr_sharpness", 0.0, 1.0, 0.1,
               "Sharpening after AMD FSR (0 = off)."));
    fsr_scene_sharpness.display_scale = 100.0;
    fsr_scene_sharpness.format = "%.0f%%";
    fsr_scene_sharpness.shown_if_cvar = "fsr_mode";
    fsr_scene_sharpness.shown_if_values = {"native_aa", "quality", "balanced", "performance",
                                           "ultra_performance"};
    graphics.items.push_back(choice(
        "Anti-aliasing", "swap_post_effect",
        {{"none", "Off"}, {"fxaa", "FXAA"}, {"fxaa_extreme", "FXAA (strong)"}},
        "Smooths jagged edges. Softens the image a little."));
    graphics.items.push_back(choice(
        "Sharpen / upscale", "present_effect",
        {{"bilinear", "Off"},
         {"cas", "AMD CAS"},
         {"fsr", "AMD FSR 1"},
         {"fsr2", "AMD FSR 2"},
         {"fsr3", "AMD FSR 3"}},
        "A filter on the whole finished picture (the older way, before DLSS / AMD FSR above). "
        "CAS keeps the Resolution and only sharpens; FSR 1-3 render below it and upscale to "
        "it, for more FPS."));
    Item& quality = graphics.items.emplace_back(choice(
        "Upscale quality", "present_fsr_quality_mode",
        {{"auto", "Native"},
         {"nativeaa", "Native AA"},
         {"quality", "Quality"},
         {"balanced", "Balanced"},
         {"performance", "Performance"},
         {"ultra_performance", "Ultra Performance"}},
        "How far below the Resolution FSR renders. Lower settings give more FPS and a softer "
        "image."));
    quality.shown_if_cvar = "present_effect";
    quality.shown_if_values = fsr_effects;
    Item& cas_sharpness = graphics.items.emplace_back(
        number("Sharpness", "present_cas_additional_sharpness", 0.0, 1.0, 0.1,
               "Extra sharpening on top of AMD CAS."));
    cas_sharpness.display_scale = 100.0;
    cas_sharpness.format = "%.0f%%";
    cas_sharpness.shown_if_cvar = "present_effect";
    cas_sharpness.shown_if_values = {"cas"};
    // FSR takes a sharpness reduction in stops: 0 = sharpest.
    Item& fsr_sharpness = graphics.items.emplace_back(
        number("Sharpness", "present_fsr_sharpness_reduction", 0.0, 2.0, 0.2,
               "Sharpening after the FSR upscale."));
    fsr_sharpness.display_scale = -50.0;
    fsr_sharpness.display_offset = 100.0;
    fsr_sharpness.format = "%.0f%%";
    fsr_sharpness.shown_if_cvar = "present_effect";
    fsr_sharpness.shown_if_values = fsr_effects;
    graphics.items.push_back(choice(
        "Texture filtering", "anisotropic_override",
        {{"-1", "Game"}, {"1", "1x"}, {"2", "2x"}, {"3", "4x"}, {"4", "8x"}, {"5", "16x"}},
        "Keeps textures sharp when seen at an angle, like the floor."));
    Item& texture_detail = graphics.items.emplace_back(
        number("Texture detail", "texture_lod_bias", -2.0, 0.0, 0.25,
               "Sharper textures on distant surfaces. NVIDIA recommends -1 with DLSS (its "
               "lower render resolution is made up for by itself); without DLSS, below -0.5 "
               "can shimmer."));
    texture_detail.format = "%.2f";
    graphics.items.push_back(toggle(
        "Texture pack", "texture_replace_enabled",
        "HD textures from the textures\\replace folder next to burstlimit.exe."));
    Item& preload = graphics.items.emplace_back(toggle(
        "Preload textures", "texture_replace_preload",
        "Loads the whole texture pack into memory at startup, so textures don't stutter the "
        "first time they show up. Applies after a restart."));
    preload.shown_if_cvar = "texture_replace_enabled";
    preload.shown_if_values = {"true"};
    // Download HD Texture Pack: only when texture_pack_url says where from.
    if (BurstLimitTexPackConfigured()) {
      // The pack's author, in its texts and with a link to their page.
      const BurstLimitTexPackStatus pack_now = BurstLimitTexPackGetStatus();
      const std::string pack_credit = BurstLimitTexPackCreditLine(pack_now);
      Item& pack_download = graphics.items.emplace_back();
      pack_download.kind = Item::Kind::kAction;
      pack_download.label = "Download HD Texture Pack";
      pack_download.action_label = "Download";
      pack_download.help =
          "Downloads the HD texture pack into textures\\replace, checks it and prepares it for "
          "fast loading (one time). You can keep playing meanwhile; restart the game to see it." +
          (pack_credit.empty() ? std::string() : " " + pack_credit + ".");
      pack_download.action = [](const std::string&) {
        BurstLimitTexPackStart([] { rex::ReXApp::SaveConfigCommand(); });
      };
      Item& pack_page = graphics.items.emplace_back();
      pack_page.kind = Item::Kind::kAction;
      pack_page.label = "HD Texture Pack link";
      pack_page.action_label = "Open in browser";
      pack_page.help =
          "Opens the pack's download page in your browser (if the download here fails, e.g. "
          "Google Drive's daily limit). Extract the archive's replace folder into the game's "
          "textures folder (textures\\replace), then turn Texture pack on.";
      pack_page.action = [](const std::string&) { BurstLimitTexPackOpenPage(); };
      if (!pack_now.credit_link.empty()) {
        Item& pack_author = graphics.items.emplace_back();
        pack_author.kind = Item::Kind::kAction;
        pack_author.label = "HD Texture Pack author";
        pack_author.action_label = "Open in browser";
        pack_author.help = pack_credit + ". Opens " + pack_now.credit_link + " in your browser.";
        pack_author.action = [](const std::string&) { BurstLimitTexPackOpenCreditLink(); };
      }
    }
    // The pack's download / fast copy, while there's something to tell.
    graphics.status = []() -> rex::ui::QuickMenuStatus {
      const BurstLimitTexPackStatus pack = BurstLimitTexPackGetStatus();
      using State = BurstLimitTexPackStatus::State;
      // Short (a longer status leaves the help below too small): the author's link is in the
      // Download / author items' help.
      const std::string by = pack.credit.empty() ? std::string() : " Pack by " + pack.credit + ".";
      switch (pack.state) {
        case State::kError:
          return {pack.text + ": " + pack.error, true};
        case State::kDone:
          return {"HD Texture Pack ready - restart the game to use it." + by, false};
        case State::kChecking:
        case State::kDownloading:
        case State::kVerifying:
        case State::kExtracting:
        case State::kPreparing:
          return {pack.text, false};
        default:
          return {};
      }
    };

    rex::ui::QuickMenuSection& effects = menu.sections.emplace_back();
    effects.title = "EFFECTS";
    Item& fov = effects.items.emplace_back(
        number("Field of view", "field_of_view", 50.0, 200.0, 5.0,
               "How much of the stage you see. 100% is the original view, higher is wider."));
    fov.format = "%.0f%%";
    effects.items.push_back(toggle("Depth of field", "depth_of_field",
                                   "Blurs the background behind the fighters."));
    effects.items.push_back(toggle(
        "Glow blur", "glow_blur",
        "Soft glow around bright parts. Leaves a halo around the characters at high "
        "resolution."));
    effects.items.push_back(
        toggle("Motion blur", "motion_blur", "Directional blur during fast moves."));
    effects.items.push_back(toggle(
        "Soft filter", "soft_filter",
        "The game's soft look: a slight blur over the whole picture, made for 720p. Above "
        "1280x720 it blurs a lot - keep it off for the real sharpness of the resolution."));

    rex::ui::QuickMenuSection& game = menu.sections.emplace_back();
    game.title = "GAME";
    game.items.push_back(choice(
        "Input delay", "input_delay",
        {{"reduced", "Reduced"}, {"original", "Original"}},
        "Offline fights: Original keeps the game's own 3 frames (50 ms) between a press and "
        "its move, as on the Xbox 360. Reduced removes them - the move starts on the next "
        "frame (the CPU fighter answers sooner too). From the next fight. Online always uses "
        "Online input delay."));
    game.items.push_back(toggle(
        "Ki charge (hold L3)", "ki_charge",
        "Hold L3 (press the left stick) in a fight to power up and fill the Ki gauge faster, "
        "like in Shin Budokai - on the ground or in the air. Let go, get hit or fill the gauge "
        "to stop. Online, the host's setting is used."));
    Item& ki_speed = game.items.emplace_back(choice(
        "Ki charge speed", "ki_charge_rate",
        {{"10", "Slow"}, {"16", "Normal"}, {"25", "Fast"}},
        "How fast holding L3 fills the Ki gauge (Normal: an empty gauge in about 2.4 s). "
        "Online, the host's setting is used."));
    ki_speed.shown_if_cvar = "ki_charge";
    ki_speed.shown_if_values = {"true"};
    game.items.push_back(toggle(
        "Drama sequences", "drama_pieces",
        "Drama Pieces: the short cut-scenes that interrupt a fight (a partner stepping in, story "
        "moments in Z Chronicles). Off = none, in every mode; the opening / ending scenes stay "
        "(the game's own cut-scenes rule decides those). From the next fight. Online, the "
        "host's setting is used by both players."));
    game.items.push_back(toggle(
        "Stage transitions", "stage_transitions",
        "The short cinematic that sends the fight to the stage's aerial version after a big hit. "
        "Off = the fight stays on its stage. Online, the host's setting is used (in Player Match "
        "rooms: the Room Rules row)."));
    game.items.push_back(toggle("Vibration", "vibration", "Controller vibration."));
    // What each controller button does in a fight (burstlimit_buttonmap.cpp).
    BurstLimitButtonMapMenu(game);
    game.items.push_back(choice(
        "Button icons", "button_icons",
        {{"auto", "Auto"},
         {"xbox", "Xbox"},
         {"playstation", "PlayStation"},
         {"switch", "Nintendo Switch"},
         {"keyboard", "Keyboard"}},
        "Which buttons the game shows in its prompts, command lists, tutorials and fight HUD "
        "(and this menu). Auto follows what you play with: the controller in use (Xbox for an "
        "unknown pad), or the keys bound to the buttons once you play on the keyboard. Applies "
        "right away."));
    game.items.push_back(choice(
        "Menu buttons", "quick_menu_buttons",
        {{"back+start", "Back + Start"}, {"l3+r3", "L3 + R3"}, {"none", "Keyboard only"}},
        "Controller buttons that open this menu. F1 on the keyboard always does."));
    game.items.push_back(toggle(
        "Start screen", "start_screen",
        "The screen before the game starts: Play, mods, settings, updates and who's online "
        "right now. From the next start."));
    game.items.push_back(toggle(
        "Skip intro", "skip_intro",
        "Starts at the main menu: no logos, opening movie or title, and your save is loaded "
        "on the way. From the next start."));
    game.items.push_back(toggle(
        "Menu sounds", "menu_sounds",
        "The game's own sounds in this menu and the start screen."));
    game.items.push_back(toggle(
        "Discord status", "discord_presence",
        "Shows on your Discord profile that you're playing, and what: the menus, Z Chronicles, "
        "Training, Versus or online. Needs the Discord app running on this PC."));
    game.items.push_back(toggle(
        "Free camera", "free_camera",
        "Fly the camera, also in cinematics (Y in this menu): left stick moves, right stick "
        "looks, LB/RB down/up, LT/RT slower/faster, D-pad zoom and tilt, A HUD, X freeze, Y "
        "resets, B exits."));
    game.items.push_back(toggle(
        "Freeze game", "freeze_game",
        "Stops the fight and its cinematics - characters, effects, cutscenes - while the "
        "picture stays, for the free camera. Offline only."));
    game.items.push_back(key("Free camera key", "bind_free_camera",
                             "Keyboard key that turns the free camera on and off. Press A or "
                             "Enter, then the key to use."));
    game.items.push_back(key("Freeze key", "bind_freeze_game",
                             "Keyboard key that freezes and unfreezes the game. Press A or "
                             "Enter, then the key to use."));
    // Unlock everything (burstlimit_saves.cpp), with a confirm step.
    BurstLimitUnlockMenu(game);
    BurstLimitAchievementsMenu(game);
    // Exit game (burstlimit_exit.cpp), with a confirm step.
    BurstLimitExitMenu(game);
    menu.quick_toggle_label = "Free camera";
    menu.quick_toggle_cvar = "free_camera";

    // Keyboard play (the SDK's keyboard/mouse device, on by default): the
    // keys of each controller button, rebindable here.
    rex::ui::QuickMenuSection& controls = menu.sections.emplace_back();
    controls.title = "KEYBOARD";
    controls.items.push_back(toggle(
        "Keyboard play", "mnk_mode",
        "Play with the keyboard, with or without a controller (both work together). Arrows / "
        "WASD move, Enter confirms (and pauses a fight), Esc goes back."));
    controls.items.push_back(choice(
        "Keyboard player", "keyboard_player", {{"1", "Player 1"}, {"2", "Player 2"}},
        "Player 1: the keyboard and the first controller are both player 1. Player 2: the "
        "keyboard is player 2 next to a controller (local Versus: press Start / Enter on the "
        "Versus screen with each)."));
    const char* const kPressKey = " Press A or Enter, then the key to use.";
    struct KeyRow {
      const char* label;
      const char* cvar;
      const char* help;
    };
    const KeyRow kKeys[] = {
        {"Guard (A)", "keybind_a", "Guard, and A in the menus."},
        {"Ki Blast (B)", "keybind_b", "Ki Blast, and B in the menus."},
        {"Rush Attack (X)", "keybind_x", "Rush Attack (X)."},
        {"Smash Attack (Y)", "keybind_y", "Smash Attack (Y)."},
        {"Aura Spark (LB)", "keybind_left_shoulder", "Aura Spark (LB)."},
        {"Transform (RB)", "keybind_right_shoulder", "Transform (RB)."},
        {"Blow-Away Attack (LT)", "keybind_left_trigger", "Blow-Away Attack (LT)."},
        {"Pursuit (RT)", "keybind_right_trigger",
         "Pursuit (RT) - also held for the RT moves of the command list."},
        {"Up", "keybind_lstick_up", "Move up (left stick). The arrow keys also move."},
        {"Down", "keybind_lstick_down", "Move down (left stick). The arrow keys also move."},
        {"Left", "keybind_lstick_left", "Move left (left stick). The arrow keys also move."},
        {"Right", "keybind_lstick_right", "Move right (left stick). The arrow keys also move."},
        {"Ki charge (L3)", "keybind_lstick_press", "L3: the Ki charge when it's on (GAME)."},
        {"Start / Pause", "keybind_start", "Start: pauses a fight."},
        {"Back", "keybind_back", "The Back button."},
        {"Menu confirm", "keybind_menu_confirm",
         "Confirms in the menus (A; Start at the title), pauses a fight."},
        {"Menu back", "keybind_menu_back", "Goes back in the menus (B), pauses a fight."},
    };
    for (const KeyRow& row : kKeys) {
      controls.items.push_back(key(row.label, row.cvar, std::string(row.help) + kPressKey));
    }
    Item& reset_keys = controls.items.emplace_back();
    reset_keys.kind = Item::Kind::kAction;
    reset_keys.label = "Default keys";
    reset_keys.action_label = "Reset";
    reset_keys.help = "Puts every key of keyboard play back to the default.";
    reset_keys.action = [](const std::string&) {
      for (const std::string& flag :
           rex::cvar::ListFlagsByCategory("Input/Keybinds/Controller")) {
        if (const rex::cvar::FlagEntry* info = rex::cvar::GetFlagInfo(flag)) {
          rex::cvar::SetFlagByName(flag, info->default_value);
        }
      }
      rex::ReXApp::SaveConfigCommand();
      REXLOG_INFO("Settings menu: keyboard keys reset to the defaults");
    };

    rex::ui::QuickMenuSection& online_section = menu.sections.emplace_back();
    online_section.title = "ONLINE";
    // The netcode is a Player Match room rule (Room Rules > Netcode, the host's choice for both players;
    // burstlimit_online_rules.cpp); matches without room rules use rollback - no settings entry.
    online_section.items.push_back(choice(
        "Online input delay", "online_input_delay",
        {{"auto", "Auto (from the ping)"},
         {"2", "2 frames"},
         {"3", "3 frames"},
         {"4", "4 frames"},
         {"5", "5 frames"},
         {"6", "6 frames"},
         {"7", "7 frames"},
         {"8", "8 frames"},
         {"off", "Game default"}},
        "Online (lobby): how many frames your presses wait before they act. Auto is best: with "
        "Rollback netcode the fight runs at 2 to 4 frames and hides the rest of the ping by predicting the other "
        "player; with Classic netcode the delay follows the ping (2 frames ~ 25 ms one way, 4 ~ 55 ms, "
        "6 ~ 90 ms, 8 ~ 120 ms). A fixed number is used as it is, in both netcodes. The host's choice "
        "is used by both players. Game default = the older Online input speed (Radmin / LAN)."));
    online_section.items.push_back(toggle(
        "Change delay in a match", "online_live_delay",
        "Classic netcode only: in a lobby match either player can change the input delay for both "
        "while fighting: Back + D-pad up / down, or F6 / F5 on the keyboard (2 to 8 frames). Off on "
        "either PC = it stays as picked. Each new match starts at the room's delay again. Rollback "
        "matches pick their delay by themselves."));
    online_section.items.push_back(choice(
        "Connection display", "online_stats_overlay",
        {{"ping", "Ping and delay"}, {"full", "Full"}, {"off", "Off"}},
        "A small line in the bottom left corner of an online fight: the netcode in use, the ping to the "
        "other player and the input delay in frames (white, yellow above 150 ms, red above 250 ms). Full "
        "also shows how many frames the fight runs ahead of the other player's inputs (what rollback has "
        "to predict). Useful when you report a slow or jumpy match."));
    Item& online = online_section.items.emplace_back(choice(
        "Online input speed", "online_tick_sleep",
        {{"0", "LAN"}, {"1", "Fast"}, {"2", "Normal"}, {"3", "Game default"}},
        "How often online matches exchange inputs over Radmin / LAN, or in the lobby with "
        "Online input delay on Game default: Fast for a good ping, Normal for an average one. "
        "Both players must pick the same."));
    // Only matters when no lobby input delay is picked (Radmin / LAN, or Game default).
    online.shown_if_cvar = "online_input_delay";
    online.shown_if_values = {"off"};
    online_section.items.push_back(toggle(
        "Start transformed (RB / LB)", "start_forms",
        "On the character select, RB / LB pick the form a character starts the match in "
        "(Super Saiyan Goku, Final Form Frieza, Perfect Cell...) - online and offline. Online, "
        "the host's setting is used by both players."));

    // Online rankings + your ranked line (burstlimit_ranked.cpp).
    BurstLimitRankedMenu(menu);

    // Export / import of the save (burstlimit_saves.cpp).
    BurstLimitSavesMenu(menu);
  }

  static std::filesystem::path ExeDirectory() {
    wchar_t exe_path[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
      return std::filesystem::current_path();
    }
    return std::filesystem::path(exe_path).parent_path();
  }

  // Portable build: always load game files beside burstlimit.exe.
  // This intentionally ignores stale game_data_root values from old configs.
  void OnConfigurePaths(rex::PathConfig& paths) override {
    wchar_t exe_path[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);

    if (length == 0 || length >= MAX_PATH) {
      return;
    }

    const auto local_game_root =
        std::filesystem::path(exe_path).parent_path() / L"game_data_root";

    // The folder next to the executable, unless --game_data_root (or the
    // config) names another one.
    if (paths.game_data_root.empty() &&
        std::filesystem::exists(local_game_root / L"default.xex")) {
      paths.game_data_root = local_game_root;
    }
  }

 private:
  std::unique_ptr<rex::ui::ImGuiDialog> start_form_tags_;
  std::unique_ptr<rex::ui::ImGuiDialog> online_notice_;
  std::unique_ptr<rex::ui::ImGuiDialog> online_rules_;
  std::unique_ptr<rex::ui::ImGuiDialog> ranked_overlay_;
  std::unique_ptr<rex::ui::ImGuiDialog> mods_panel_;
  std::unique_ptr<rex::ui::ImGuiDialog> button_screen_;
  std::unique_ptr<rex::ui::ImGuiDialog> training_panel_;
  std::unique_ptr<rex::ui::ImGuiDialog> achievements_window_;
  std::unique_ptr<rex::ui::ImGuiDialog> installer_;
  std::unique_ptr<rex::ui::ImGuiDialog> start_screen_;
  bool early_setup_done_ = false;
};
