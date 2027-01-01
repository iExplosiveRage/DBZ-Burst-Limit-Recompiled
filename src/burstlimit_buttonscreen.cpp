// "Controller" (main menu, and F1 > GAME > Controller buttons): the game's
// controller picture with every button's action beside it, in the style of the
// game's Control Settings. A on a button picks its action from a list; the
// same action can be on several buttons. What the picks do in a fight is
// burstlimit_buttonmap.cpp's part.

#include <algorithm>
#include <array>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <imgui.h>

#include <rex/cvar.h>
#include <rex/input/input.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/immediate_drawer.h>

#include "burstlimit_buttonmap.h"
#include "burstlimit_menuart.h"

// burstlimit_buttons.cpp
int BurstLimitControllerStyle();
bool BurstLimitControllerPicture(int style, int shrink, BurstLimitTexture& image);
bool BurstLimitControllerIcon(int style, int button, int size, BurstLimitTexture& image);
// burstlimit_menusound.cpp
void BurstLimitPlayMenuSound(int sound);

namespace {

std::atomic<bool> g_open_request{false};

constexpr int kSoundMove = 0, kSoundConfirm = 1, kSoundBack = 2;

constexpr uint16_t kPadUp = 0x0001;
constexpr uint16_t kPadDown = 0x0002;
constexpr uint16_t kPadLeft = 0x0004;
constexpr uint16_t kPadRight = 0x0008;
constexpr uint16_t kPadLB = 0x0100;
constexpr uint16_t kPadRB = 0x0200;
constexpr uint16_t kPadA = 0x1000;
constexpr uint16_t kPadB = 0x2000;
constexpr uint16_t kPadY = 0x8000;
constexpr int16_t kStickThreshold = 16000;
constexpr double kRepeatDelay = 0.4;
constexpr double kRepeatInterval = 0.1;

// 1280x720 units. The panel, the rows beside the picture and the picture
// (464x320 as the game has it).
constexpr float kLeft = 40.0f, kRight = 1240.0f, kTop = 36.0f, kBottom = 684.0f;
constexpr float kTitleBottom = 92.0f, kFooterTop = 632.0f;
constexpr float kFirstRow = 118.0f, kPitch = 56.0f, kRowHeight = 44.0f;
constexpr float kIconCell = 48.0f, kBar = 246.0f, kCellGap = 5.0f;
constexpr float kPictureScale = 1.16f;
constexpr float kPictureX = 640.0f - 245.0f * kPictureScale, kPictureY = 124.0f;

constexpr ImU32 kWhite = IM_COL32(255, 255, 255, 255);
constexpr ImU32 kDim = IM_COL32(170, 160, 186, 255);
constexpr ImU32 kGold = IM_COL32(255, 206, 38, 255);

// The rows from the top; Left / Right goes to the nearest row across.
struct Callout {
  BurstLimitMapButton button;
  bool right;
  int slot;  // its row's place, from the top
};
constexpr Callout kCallouts[] = {
    {kMapLT, false, 0}, {kMapLB, false, 1}, {kMapL3, false, 3},
    {kMapRT, true, 0},  {kMapRB, true, 1},  {kMapX, true, 2},   {kMapY, true, 3},
    {kMapB, true, 4},   {kMapA, true, 5},   {kMapR3, true, 6},
};
constexpr int kCalloutCount = int(std::size(kCallouts));

// Where each button is on the picture (464x320) and how big, by style: Xbox,
// PlayStation, Switch; and where its line turns towards its row (x < 0: the
// line goes straight out).
struct Spot {
  float x, y, radius;
  float turn_x = -1.0f, turn_y = 0.0f;
};
constexpr Spot kSpots[3][kMapButtonCount] = {
    {{379, 203, 19}, {416.5f, 168.5f, 19}, {341, 168.5f, 19, 341, 106}, {379, 133.5f, 19},
     {112, 62, 11}, {378, 62, 11}, {128, 30, 11}, {362, 30, 11},
     {133, 149, 29}, {303, 216, 29, 330, 243}},
    {{379, 203, 19}, {416.5f, 168.5f, 19}, {341, 168.5f, 19, 341, 106}, {379, 133.5f, 19},
     {100, 71, 11}, {380, 71, 11}, {110, 38, 11}, {372, 38, 11},
     {170, 237, 29}, {308, 237, 29}},
    {{379, 203, 19}, {416.5f, 168.5f, 19}, {341, 168.5f, 19, 341, 106}, {379, 133.5f, 19},
     {84, 59, 11}, {382, 59, 11}, {96, 35, 11}, {368, 35, 11},
     {87, 130, 29}, {377, 257, 29}},
};

const char* StickName(BurstLimitMapButton button) { return button == kMapL3 ? "L3" : "R3"; }

rex::input::InputSystem* Input() {
  auto* runtime = rex::Runtime::instance();
  return runtime ? static_cast<rex::input::InputSystem*>(runtime->input_system()) : nullptr;
}

// All controllers together (the left stick as the D-pad).
uint16_t ReadPad() {
  auto* input = Input();
  uint16_t buttons = 0;
  for (uint32_t user = 0; input && user < rex::input::kMaxGuestUsers; ++user) {
    rex::input::X_INPUT_STATE state = {};
    if (input->GetStateForUI(user, &state) != rex::X_RESULT(0)) {
      continue;
    }
    buttons |= uint16_t(state.gamepad.buttons);
    const int16_t lx = state.gamepad.thumb_lx, ly = state.gamepad.thumb_ly;
    if (ly > kStickThreshold) buttons |= kPadUp;
    if (ly < -kStickThreshold) buttons |= kPadDown;
    if (lx > kStickThreshold) buttons |= kPadRight;
    if (lx < -kStickThreshold) buttons |= kPadLeft;
  }
  return buttons;
}

class ButtonScreen final : public rex::ui::ImGuiDialog {
 public:
  ButtonScreen(rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate_drawer,
               std::function<void(std::function<void()>)> defer)
      : ImGuiDialog(drawer),
        immediate_drawer_(immediate_drawer),
        defer_(std::move(defer)),
        pad_(std::make_shared<SharedPad>()) {}

  ~ButtonScreen() override {
    if (open_) {
      Close();
    }
  }

 protected:
  void OnDraw(ImGuiIO& io) override {
    if (!open_ && !g_open_request.load(std::memory_order_relaxed)) {
      return;
    }
    ImGui::SetCurrentContext(io.Ctx);
    BurstLimitMenuArt* art = BurstLimitSharedMenuArt();
    if (!art || !art->Ready(immediate_drawer_)) {
      return;  // still decoding: opens when it's there
    }
    const double now = ImGui::GetTime();
    if (!open_) {
      Open(now);
    }
    // The controllers are read after the paint, for the next frame.
    if (!pad_->pending && defer_) {
      pad_->pending = true;
      defer_([pad = pad_]() {
        pad->buttons = ReadPad();
        pad->valid = true;
        pad->pending = false;
      });
    }
    HandleInput(now);
    if (open_) {
      Draw(io, *art, now);
    }
  }

 private:
  struct SharedPad {
    uint16_t buttons = 0;
    bool valid = false;
    bool pending = false;
  };
  enum class List { kNone, kActions, kReset };

  void Open(double now) {
    open_ = true;
    open_time_ = now;
    player_ = 0;
    selected_ = 0;
    list_ = List::kNone;
    pad_seen_ = false;
    back_held_ = false;
    pad_->valid = false;  // the last read is from the last time
    if (auto* input = Input()) {
      input->AddUIInputBlocker();
      blocking_ = true;
    }
  }

  void Close() {
    open_ = false;
    g_open_request.store(false, std::memory_order_relaxed);
    if (blocking_) {
      blocking_ = false;
      if (auto* input = Input()) {
        input->RemoveUIInputBlocker();
      }
    }
    REXLOG_INFO("Controller buttons: closed");
  }

  BurstLimitMapButton Selected() const { return kCallouts[selected_].button; }

  void HandleInput(double now) {
    int move = 0, side = 0;
    bool confirm = false, back = false, reset = false;
    int player = 0;
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) move = -1;
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) move = 1;
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) side = -1;
    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) side = 1;
    if ((ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
         ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) &&
        !rex::cvar::Query<bool>("mnk_mode")) {
      confirm = true;  // with keyboard play on, Enter comes as the pad's A
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) back = true;

    if (pad_->valid) {
      const uint16_t buttons = pad_->buttons;
      const uint16_t direction = buttons & kPadUp      ? kPadUp
                                 : buttons & kPadDown  ? kPadDown
                                 : buttons & kPadLeft  ? kPadLeft
                                 : buttons & kPadRight ? kPadRight
                                                       : uint16_t(0);
      if (!pad_seen_) {
        // What's held as the screen opens (the A that opened it) isn't a press.
        pad_seen_ = true;
        last_buttons_ = buttons;
        repeat_direction_ = direction;
        repeat_time_ = DBL_MAX;
      }
      const uint16_t pressed = buttons & ~last_buttons_;
      last_buttons_ = buttons;
      confirm |= (pressed & kPadA) != 0;
      reset = (pressed & kPadY) != 0;
      player = pressed & kPadRB ? 1 : pressed & kPadLB ? -1 : 0;
      // Closed once B is let go, so the game doesn't get it as a press.
      back_held_ |= (pressed & kPadB) != 0;
      if (back_held_ && !(buttons & kPadB)) {
        back_held_ = false;
        back = true;
      }
      bool fire = false;
      if (direction != repeat_direction_) {
        repeat_direction_ = direction;
        repeat_time_ = now + kRepeatDelay;
        fire = direction != 0;
      } else if (direction && now >= repeat_time_) {
        repeat_time_ = now + kRepeatInterval;
        fire = true;
      }
      if (fire) {
        if (direction == kPadUp) move = -1;
        if (direction == kPadDown) move = 1;
        if (direction == kPadLeft) side = -1;
        if (direction == kPadRight) side = 1;
      }
    }

    if (list_ != List::kNone) {
      const int count = list_ == List::kActions ? int(BurstLimitMapActionCount()) : 2;
      if (move) {
        list_row_ = (list_row_ + move + count) % count;
        BurstLimitPlayMenuSound(kSoundMove);
      }
      if (back) {
        BurstLimitPlayMenuSound(kSoundBack);
        list_ = List::kNone;
      } else if (confirm) {
        const bool keep = list_ == List::kReset && list_row_ == 0;
        BurstLimitPlayMenuSound(keep ? kSoundBack : kSoundConfirm);
        if (list_ == List::kActions) {
          BurstLimitMapSet(player_, Selected(), size_t(list_row_));
        } else if (!keep) {
          BurstLimitMapReset(player_);
        }
        list_ = List::kNone;
      }
      return;
    }
    if (back) {
      BurstLimitPlayMenuSound(kSoundBack);
      Close();
      return;
    }
    if (player && player_ != (player > 0 ? 1 : 0)) {
      player_ = player > 0 ? 1 : 0;
      BurstLimitPlayMenuSound(kSoundMove);
    }
    if (move || side) {
      const int before = selected_;
      Move(move, side);
      if (selected_ != before) {
        BurstLimitPlayMenuSound(kSoundMove);
      }
    }
    if (confirm) {
      BurstLimitPlayMenuSound(kSoundConfirm);
      list_ = List::kActions;
      list_row_ = int(BurstLimitMapGet(player_, Selected()).action);
    } else if (reset) {
      BurstLimitPlayMenuSound(kSoundConfirm);
      list_ = List::kReset;
      list_row_ = 0;
    }
  }

  void Move(int move, int side) {
    const Callout& from = kCallouts[selected_];
    if (move) {
      // Around within the column.
      int first = 0, last = kCalloutCount - 1;
      while (kCallouts[first].right != from.right) ++first;
      while (kCallouts[last].right != from.right) --last;
      const int count = last - first + 1;
      selected_ = first + (selected_ - first + move + count) % count;
      return;
    }
    if (from.right == (side > 0)) {
      return;
    }
    int best = selected_, distance = 100;
    for (int i = 0; i < kCalloutCount; ++i) {
      const int d = std::abs(kCallouts[i].slot - from.slot);
      if (kCallouts[i].right != from.right && d < distance) {
        distance = d;
        best = i;
      }
    }
    selected_ = best;
  }

  // The controller in use and its icons (UI thread); `pixels` = how wide the
  // picture is drawn.
  void RefreshPictures(float pixels) {
    const int style = std::clamp(BurstLimitControllerStyle(), 0, 2);
    // Never drawn at less than half its size: no aliasing.
    const int shrink = pixels > 928.0f ? 1 : pixels > 464.0f ? 2 : 4;
    if (style == style_ && shrink == shrink_) {
      return;
    }
    auto make = [this](const BurstLimitTexture& image) {
      return immediate_drawer_->CreateTexture(image.width, image.height,
                                              rex::ui::ImmediateTextureFilter::kLinear, false,
                                              image.rgba.data());
    };
    BurstLimitTexture image;
    picture_ = BurstLimitControllerPicture(style, shrink, image) ? make(image) : nullptr;
    if (style != style_) {
      for (int i = 0; i < int(icons_.size()); ++i) {
        icons_[size_t(i)] = BurstLimitControllerIcon(style, i, 96, image) ? make(image) : nullptr;
      }
    }
    style_ = style;
    shrink_ = shrink;
  }

  void Draw(ImGuiIO& io, const BurstLimitMenuArt& art, double now) {
    // The game's 16:9 picture, letterboxed in the window; 720p units.
    const float width = std::min(io.DisplaySize.x, io.DisplaySize.y * 16.0f / 9.0f);
    const float u = width / 1280.0f;
    const ImVec2 origin((io.DisplaySize.x - width) * 0.5f,
                        (io.DisplaySize.y - 720.0f * u) * 0.5f);
    auto at = [&](float x, float y) { return ImVec2(origin.x + x * u, origin.y + y * u); };
    const float fade = float(std::clamp((now - open_time_) / 0.12, 0.0, 1.0));
    auto alpha = [fade](ImU32 color) {
      const uint32_t a = (color >> IM_COL32_A_SHIFT) & 0xFF;
      return (color & ~IM_COL32_A_MASK) | (uint32_t(float(a) * fade) << IM_COL32_A_SHIFT);
    };
    RefreshPictures(464.0f * kPictureScale * u * std::max(1.0f, io.DisplayFramebufferScale.x));
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    // Text with its middle at y; align 0 left, 0.5 centered, 1 right.
    auto text = [&](float x, float y, float size, const std::string& words, ImU32 color,
                    float align = 0.0f) {
      const float w = art.Text(nullptr, ImVec2(), size * u, words, 0) / u;
      art.Text(draw, at(x - w * align, y - size * 0.5f), size * u, words, alpha(color));
      return w;
    };

    draw->AddRectFilled(ImVec2(0, 0), io.DisplaySize, alpha(IM_COL32(0, 0, 0, 150)));
    // Nothing of the menu behind shows through the panel.
    draw->AddRectFilled(at(kLeft + 1, kTop + 1), at(kRight - 1, kBottom - 1),
                        alpha(IM_COL32(16, 6, 22, 255)), 14.0f * u);
    art.Panel(draw, at(kLeft, kTop), at(kRight, kBottom), at(0, kTitleBottom).y,
              at(0, kFooterTop).y, u / 1.5f, fade);
    const float title_y = (kTop + kTitleBottom) * 0.5f;
    text(kLeft + 26.0f, title_y, 38.0f, "Controller", kWhite);

    // Player 1 | Player 2, LB / RB beside them.
    const float tab_width = 150.0f;
    float x = kRight - 78.0f - tab_width * 2.0f;
    auto shoulder = [&](BurstLimitMapButton button, float left) {
      // The dark icon on a light plate, to be seen on the black bar.
      draw->AddRectFilled(at(left, title_y - 17.0f), at(left + 42.0f, title_y + 17.0f),
                          alpha(IM_COL32(200, 190, 214, 255)), 6.0f * u);
      ButtonIcon(draw, art, button, at(left + 4.0f, title_y - 17.0f), 34.0f * u, alpha(kWhite));
    };
    shoulder(kMapLB, x - 48.0f);
    for (int i = 0; i < 2; ++i, x += tab_width) {
      if (i == player_) {
        draw->AddRectFilled(at(x + 4, title_y - 18), at(x + tab_width - 4, title_y + 18),
                            alpha(IM_COL32(110, 72, 176, 255)), 8.0f * u);
      }
      text(x + tab_width * 0.5f, title_y, 28.0f, i ? "Player 2" : "Player 1",
           i == player_ ? kWhite : kDim, 0.5f);
    }
    shoulder(kMapRB, x + 6.0f);

    if (picture_) {
      draw->AddImage(reinterpret_cast<ImTextureID>(picture_.get()), at(kPictureX, kPictureY),
                     at(kPictureX + 464.0f * kPictureScale, kPictureY + 320.0f * kPictureScale),
                     ImVec2(0, 0), ImVec2(1, 1), alpha(kWhite));
    }
    // The lines first (the selected one last, over the others), then the rows.
    for (int pass = 0; pass < 2; ++pass) {
      for (int i = 0; i < kCalloutCount; ++i) {
        if ((i == selected_) == (pass == 1)) {
          DrawLine(draw, at, u, fade, kCallouts[i], i == selected_);
        }
      }
    }
    for (int i = 0; i < kCalloutCount; ++i) {
      DrawRow(draw, art, at, u, fade, i);
    }

    // What to know: actions left without a button, then a line of help.
    const std::string missing = BurstLimitMapMissing(player_);
    const float middle = 640.0f;
    if (BurstLimitMapGet(player_, Selected()).off) {
      text(middle, 548.0f, 27.0f, "Ki charge is off. Turn it on in F1 > GAME.", kGold, 0.5f);
    } else if (!missing.empty()) {
      text(middle, 548.0f, 27.0f, "On no button: " + missing, kGold, 0.5f);
    }
    text(middle, 578.0f, 25.0f, "The same action can be on several buttons.", kWhite, 0.5f);
    text(middle, 606.0f, 25.0f,
         player_ ? "Player 2 = the second player of a local Versus fight."
                 : "The menus keep their own buttons.",
         kDim, 0.5f);

    // The prompts.
    const float footer_y = (kFooterTop + kBottom) * 0.5f;
    auto prompts = [&](bool paint) {
      float px = paint ? 640.0f - prompts_width_ * 0.5f : 0.0f;
      const float start = px;
      auto prompt = [&](int icon, const char* label, bool arrow) {
        if (paint) {
          art.Icon(draw, icon, at(px, footer_y - 15.0f), 30.0f * u,
                   alpha(arrow ? kGold : kWhite));
          if (arrow) {
            art.Icon(draw, icon, at(px + 24.0f, footer_y - 15.0f), 30.0f * u, alpha(kGold), 2);
          }
          art.Text(draw, at(px + (arrow ? 58.0f : 34.0f), footer_y - 15.0f), 30.0f * u, label,
                   alpha(kWhite));
        }
        px += (arrow ? 58.0f : 34.0f) + art.Text(nullptr, ImVec2(), 30.0f * u, label, 0) / u +
              30.0f;
      };
      prompt(BurstLimitMenuArt::kArrowUp, "Select", true);
      prompt(BurstLimitMenuArt::kButtonA, list_ == List::kNone ? "Change" : "Confirm", false);
      if (list_ == List::kNone) {
        prompt(BurstLimitMenuArt::kButtonY, "Default buttons", false);
      }
      prompt(BurstLimitMenuArt::kButtonB, "Back", false);
      return px - start - 30.0f;
    };
    prompts_width_ = prompts(false);
    prompts(true);

    if (list_ != List::kNone) {
      DrawList(draw, art, at, u, fade);
    }
  }

  // A button's own icon; L3 / R3, which the game has none of, as a stick top.
  void ButtonIcon(ImDrawList* draw, const BurstLimitMenuArt& art, BurstLimitMapButton button,
                  ImVec2 min, float size, ImU32 tint) const {
    if (button < icons_.size()) {
      if (const auto& icon = icons_[button]) {
        draw->AddImage(reinterpret_cast<ImTextureID>(icon.get()), min,
                       ImVec2(min.x + size, min.y + size), ImVec2(0, 0), ImVec2(1, 1), tint);
      }
      return;
    }
    const ImU32 a = tint & IM_COL32_A_MASK;
    const ImVec2 center(min.x + size * 0.5f, min.y + size * 0.5f);
    draw->AddCircleFilled(center, size * 0.5f, IM_COL32(20, 20, 22, 0) | a, 40);
    draw->AddCircleFilled(center, size * 0.43f, IM_COL32(92, 92, 96, 0) | a, 40);
    draw->AddCircleFilled(center, size * 0.38f, IM_COL32(52, 52, 56, 0) | a, 40);
    const float height = size * 0.62f;
    const float w = art.Text(nullptr, ImVec2(), height, StickName(button), 0);
    art.Text(draw, ImVec2(center.x - w * 0.5f, center.y - height * 0.5f), height,
             StickName(button), tint);
  }

  static float RowTop(const Callout& callout) { return kFirstRow + kPitch * float(callout.slot); }

  template <typename At>
  void DrawLine(ImDrawList* draw, const At& at, float u, float fade, const Callout& callout,
                bool selected) const {
    const Spot& spot = kSpots[std::max(style_, 0)][callout.button];
    auto on_picture = [&](float x, float y) {
      return at(kPictureX + x * kPictureScale, kPictureY + y * kPictureScale);
    };
    const float row_y = RowTop(callout) + kRowHeight * 0.5f;
    const float inner = callout.right ? kRight - 24.0f - kBar - kCellGap - kIconCell
                                      : kLeft + 24.0f + kBar + kCellGap + kIconCell;
    const float lane = callout.right ? inner - 26.0f : inner + 26.0f;
    const float radius = spot.radius * kPictureScale * u;
    const ImVec2 center = on_picture(spot.x, spot.y);
    std::vector<ImVec2> points;
    // From the button's rim: towards its turn, or straight out.
    if (spot.turn_x >= 0.0f) {
      const ImVec2 turn = on_picture(spot.turn_x, spot.turn_y);
      const float dx = turn.x - center.x, dy = turn.y - center.y;
      const float length = std::max(1.0f, std::sqrt(dx * dx + dy * dy));
      points.push_back(ImVec2(center.x + dx / length * radius, center.y + dy / length * radius));
      points.push_back(turn);
    } else {
      points.push_back(ImVec2(center.x + (callout.right ? radius : -radius), center.y));
    }
    // Level to the picture's edge, slanted to the row, level into it.
    points.push_back(ImVec2(on_picture(callout.right ? 440.0f : 50.0f, 0).x, points.back().y));
    points.push_back(at(lane, row_y));
    points.push_back(at(inner, row_y));
    auto color = [fade](int r, int g, int b) { return IM_COL32(r, g, b, int(255.0f * fade)); };
    const ImU32 line = selected ? color(255, 206, 38) : color(214, 196, 244);
    const float thick = (selected ? 4.5f : 3.0f) * u;
    for (int pass = 0; pass < 2; ++pass) {
      const ImU32 c = pass ? line : color(16, 6, 22);
      const float t = pass ? thick : thick + 4.0f * u;
      draw->AddPolyline(points.data(), int(points.size()), c, ImDrawFlags_None, t);
      draw->AddCircle(center, radius, c, 48, t);
    }
  }

  template <typename At>
  void DrawRow(ImDrawList* draw, const BurstLimitMenuArt& art, const At& at, float u, float fade,
               int index) const {
    const Callout& callout = kCallouts[index];
    const BurstLimitMapped mapped = BurstLimitMapGet(player_, callout.button);
    const bool selected = index == selected_;
    const float y0 = RowTop(callout), y1 = y0 + kRowHeight;
    // The icon sits on the picture's side.
    const float outer = callout.right ? kRight - 24.0f : kLeft + 24.0f;
    const float bar0 = callout.right ? outer - kBar : outer;
    const float cell0 = callout.right ? bar0 - kCellGap - kIconCell : bar0 + kBar + kCellGap;
    auto color = [fade](int r, int g, int b, int a = 255) {
      return IM_COL32(r, g, b, int(float(a) * fade));
    };
    // The light plates of Control Settings, with their dark edge.
    auto plate = [&](float x0, float x1) {
      draw->AddRectFilled(at(x0 - 2, y0 - 2), at(x1 + 2, y1 + 2), color(16, 6, 22));
      const ImU32 top = selected ? color(255, 222, 110) : color(226, 218, 236);
      const ImU32 bottom = selected ? color(238, 150, 24) : color(176, 164, 194);
      draw->AddRectFilledMultiColor(at(x0, y0), at(x1, y1), top, top, bottom, bottom);
      draw->AddRectFilled(at(x0, y0), at(x1, y0 + 2), color(255, 255, 255, 170));
    };
    plate(cell0, cell0 + kIconCell);
    plate(bar0, bar0 + kBar);
    ButtonIcon(draw, art, callout.button, at(cell0 + 6.0f, y0 + 4.0f), 36.0f * u,
               color(255, 255, 255));
    std::string words = BurstLimitMapActionText(mapped.action);
    if (mapped.off) {
      words += " (off)";
    }
    // Changed buttons stand out; one that does nothing steps back.
    const ImU32 tint = mapped.nothing || mapped.off ? color(196, 188, 206)
                       : mapped.changed && !selected ? color(255, 216, 60)
                                                     : color(255, 255, 255);
    float size = 29.0f;
    float w = art.Text(nullptr, ImVec2(), size * u, words, 0) / u;
    if (const float room = kBar - 20.0f; w > room) {
      size *= room / w;
      w = room;
    }
    art.Text(draw, at(bar0 + (kBar - w) * 0.5f, y0 + (kRowHeight - size) * 0.5f), size * u, words,
             tint);
  }

  template <typename At>
  void DrawList(ImDrawList* draw, const BurstLimitMenuArt& art, const At& at, float u,
                float fade) const {
    const bool actions = list_ == List::kActions;
    const int count = actions ? int(BurstLimitMapActionCount()) : 2;
    const float pitch = 42.0f, half = actions ? 170.0f : 230.0f;
    const float height = 56.0f + 12.0f + pitch * float(count) + 24.0f;
    const float x0 = 640.0f - half, x1 = 640.0f + half;
    const float y0 = (kTitleBottom + kFooterTop - height) * 0.5f, y1 = y0 + height;
    auto color = [fade](int r, int g, int b, int a = 255) {
      return IM_COL32(r, g, b, int(float(a) * fade));
    };
    draw->AddRectFilled(at(kLeft + 3, kTitleBottom), at(kRight - 3, kFooterTop),
                        color(0, 0, 0, 120));
    art.Panel(draw, at(x0, y0), at(x1, y1), at(0, y0 + 56.0f).y, at(0, y1 - 12.0f).y, u / 1.5f,
              fade);
    if (actions) {
      ButtonIcon(draw, art, Selected(), at(x0 + 20.0f, y0 + 10.0f), 36.0f * u,
                 color(255, 255, 255));
      art.Text(draw, at(x0 + 68.0f, y0 + 12.0f), 32.0f * u, "Choose an action",
               color(255, 255, 255));
    } else {
      art.Text(draw, at(x0 + 22.0f, y0 + 12.0f), 32.0f * u,
               player_ ? "Player 2: default buttons?" : "Player 1: default buttons?",
               color(255, 255, 255));
    }
    const int current = actions ? int(BurstLimitMapGet(player_, Selected()).action) : -1;
    for (int i = 0; i < count; ++i) {
      const float top = y0 + 68.0f + pitch * float(i);
      if (i == list_row_) {
        const float mid = x0 + (x1 - x0) * 0.45f;
        const ImU32 left = color(150, 120, 214), middle = color(89, 47, 131),
                    right = color(54, 9, 85, 120);
        draw->AddRectFilledMultiColor(at(x0 + 3, top), at(mid, top + 38), left, middle, middle,
                                      left);
        draw->AddRectFilledMultiColor(at(mid, top), at(x1 - 3, top + 38), middle, right, right,
                                      middle);
      }
      const char* words = actions ? BurstLimitMapActionText(size_t(i)) : i ? "Yes" : "No";
      art.Text(draw, at(x0 + 30.0f, top + 4.0f), 31.0f * u, words,
               i == current ? color(255, 206, 38) : color(255, 255, 255));
    }
  }

  rex::ui::ImmediateDrawer* immediate_drawer_;
  std::function<void(std::function<void()>)> defer_;
  std::shared_ptr<SharedPad> pad_;

  bool open_ = false;
  bool blocking_ = false;
  double open_time_ = 0.0;
  int player_ = 0;
  int selected_ = 0;  // in kCallouts
  List list_ = List::kNone;
  int list_row_ = 0;
  float prompts_width_ = 0.0f;

  bool pad_seen_ = false;
  bool back_held_ = false;
  uint16_t last_buttons_ = 0;
  uint16_t repeat_direction_ = 0;
  double repeat_time_ = 0.0;

  int style_ = -1, shrink_ = 0;
  std::unique_ptr<rex::ui::ImmediateTexture> picture_;
  std::array<std::unique_ptr<rex::ui::ImmediateTexture>, kMapL3> icons_;
};

}  // namespace

void BurstLimitOpenButtonScreen(const char* from) {
  if (!g_open_request.exchange(true)) {
    REXLOG_INFO("Controller buttons: opened from {}", from);
  }
}

std::unique_ptr<rex::ui::ImGuiDialog> BurstLimitCreateButtonScreen(
    rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate_drawer,
    std::function<void(std::function<void()>)> defer) {
  return std::make_unique<ButtonScreen>(drawer, immediate_drawer, std::move(defer));
}
