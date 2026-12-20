#include "launcher_window.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <objidl.h>
#include <shobjidl.h>
#include <uxtheme.h>
#include <windowsx.h>

#include <algorithm>
namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus
#include <gdiplus.h>

#include <memory>
#include <string>
#include <vector>

namespace acfa_launcher {
namespace {

constexpr wchar_t kWindowClassName[] = L"AcfaPcPortLauncherWindow";
constexpr wchar_t kWindowTitle[] = L"AC: For Answer PC Remaster Launcher";

// Exact 16:10 aspect ratio matching launcher_bg.jpg (1200x749 = 1.6021:1).
constexpr int kClientLogicalW = 920;
constexpr int kClientLogicalH = 574;

constexpr UINT kMsgExtractProgress = WM_APP + 1;
constexpr UINT kMsgExtractComplete = WM_APP + 2;

constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
constexpr DWORD kDwmwaUseImmersiveDarkModeFallback = 19;

constexpr UINT_PTR kButtonSubclassId = 1;

// Control IDs
enum ControlId : WORD {
  kIdEditGamePath = 1001,
  kIdBtnBrowseIso = 1002,
  kIdBtnBrowseFolder = 1003,
  kIdBtnExtract = 1004,
  kIdComboResolution = 1101,
  kIdComboAa = 1102,
  kIdComboAo = 1103,
  kIdComboShading = 1104,
  kIdComboShadowRes = 1105,
  kIdComboDof = 1106,
  kIdComboAniso = 1107,
  kIdCheckVsync = 1108,
  kIdCheckPcss = 1109,
  kIdCheckVolfog = 1110,
  kIdBtnSave = 1201,
  kIdBtnPlay = 1202,
};

// Palette — Armored Core Industrial Dark Gunmetal
constexpr COLORREF kColorBg = RGB(0x14, 0x17, 0x1C);
constexpr COLORREF kColorCardBg = RGB(0x0F, 0x13, 0x1A);
constexpr COLORREF kColorCardBorder = RGB(0x3E, 0x4A, 0x5C);
constexpr COLORREF kColorEditBg = RGB(0x10, 0x14, 0x1B);
constexpr COLORREF kColorEditBorder = RGB(0x3A, 0x46, 0x58);
constexpr COLORREF kColorText = RGB(0xE6, 0xEC, 0xF2);
constexpr COLORREF kColorMuted = RGB(0x98, 0xA6, 0xB6);
constexpr COLORREF kColorAccent = RGB(0xE0, 0x8A, 0x2E);
constexpr COLORREF kColorAccentHover = RGB(0xF0, 0x9C, 0x3E);
constexpr COLORREF kColorAccentPressed = RGB(0xC6, 0x74, 0x1E);
constexpr COLORREF kColorSecondary = RGB(0x25, 0x2D, 0x38);
constexpr COLORREF kColorSecondaryHover = RGB(0x32, 0x3C, 0x4B);
constexpr COLORREF kColorSecondaryPressed = RGB(0x1C, 0x22, 0x2B);
constexpr COLORREF kColorSecondaryBorder = RGB(0x46, 0x53, 0x67);
constexpr COLORREF kColorDisabledBg = RGB(0x1E, 0x24, 0x2E);
constexpr COLORREF kColorDisabledBorder = RGB(0x2E, 0x36, 0x44);
constexpr COLORREF kColorDisabledText = RGB(0x62, 0x6E, 0x7E);
constexpr COLORREF kColorStatusReady = RGB(0x38, 0xC1, 0x72);
constexpr COLORREF kColorStatusWarn = RGB(0xE5, 0xA9, 0x3B);
constexpr COLORREF kColorStatusInvalid = RGB(0xE0, 0x52, 0x52);

// Logical layout constants
constexpr int kBadgeX = 16;
constexpr int kBadgeY = 12;
constexpr int kBadgeW = 398;
constexpr int kBadgeH = 36;

constexpr int kCreditsX = 16;
constexpr int kCreditsY = 56;
constexpr int kCreditsW = 398;
constexpr int kCreditsH = 118;

constexpr int kFooterPillX = 16;
constexpr int kFooterPillY = 516;
constexpr int kFooterPillW = 398;
constexpr int kFooterPillH = 44;

constexpr int kRightColX = 426;
constexpr int kRightColW = 478;

constexpr int kCard1Y = 12;
constexpr int kCard1H = 136;

constexpr int kCard2Y = 156;
constexpr int kCard2H = 294;

constexpr int kActionRowY = 458;
constexpr int kActionRowH = 38;

constexpr int kGraphicsRowY0 = 188;
constexpr int kGraphicsRowStep = 31;

std::wstring Utf8ToWide(const std::string& utf8) {
  if (utf8.empty()) {
    return {};
  }
  const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(),
                                         static_cast<int>(utf8.size()), nullptr, 0);
  if (needed <= 0) {
    return {};
  }
  std::wstring out(static_cast<size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
  return out;
}

std::string WideToUtf8(const std::wstring& wide) {
  if (wide.empty()) {
    return {};
  }
  const int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(),
                                         static_cast<int>(wide.size()), nullptr, 0, nullptr,
                                         nullptr);
  if (needed <= 0) {
    return {};
  }
  std::string out(static_cast<size_t>(needed), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), needed,
                      nullptr, nullptr);
  return out;
}

std::wstring GetControlText(HWND hwnd) {
  if (!hwnd) {
    return {};
  }
  const int len = GetWindowTextLengthW(hwnd);
  if (len <= 0) {
    return {};
  }
  std::wstring buf(static_cast<size_t>(len) + 1, L'\0');
  const int copied = GetWindowTextW(hwnd, buf.data(), len + 1);
  buf.resize(copied > 0 ? static_cast<size_t>(copied) : 0);
  return buf;
}

Gdiplus::Color ToGdipColor(COLORREF c, BYTE alpha = 255) {
  return Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c));
}

void BuildRoundedRectPath(Gdiplus::GraphicsPath& path,
                          Gdiplus::REAL x,
                          Gdiplus::REAL y,
                          Gdiplus::REAL w,
                          Gdiplus::REAL h,
                          Gdiplus::REAL r) {
  const Gdiplus::REAL d = std::min({r * 2.0f, w, h});
  if (d <= 0.0f) {
    path.AddRectangle(Gdiplus::RectF(x, y, w, h));
    return;
  }
  path.AddArc(x, y, d, d, 180.0f, 90.0f);
  path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
  path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
  path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
  path.CloseFigure();
}

void FillAndStrokeRoundRect(Gdiplus::Graphics& g,
                            Gdiplus::REAL x,
                            Gdiplus::REAL y,
                            Gdiplus::REAL w,
                            Gdiplus::REAL h,
                            Gdiplus::REAL radius,
                            const Gdiplus::Color& fill,
                            const Gdiplus::Color& border,
                            Gdiplus::REAL border_w = 1.0f) {
  Gdiplus::GraphicsPath path;
  BuildRoundedRectPath(path, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, radius);
  Gdiplus::SolidBrush brush(fill);
  g.FillPath(&brush, &path);
  if (border.GetA() > 0 && border_w > 0.0f) {
    Gdiplus::Pen pen(border, border_w);
    g.DrawPath(&pen, &path);
  }
}

void DrawFilledCircle(HDC hdc, int cx, int cy, int r, COLORREF color) {
  Gdiplus::Graphics g(hdc);
  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  Gdiplus::SolidBrush brush(ToGdipColor(color, 255));
  g.FillEllipse(&brush, cx - r, cy - r, r * 2, r * 2);
}

void AddComboItem(HWND combo, const wchar_t* text) {
  SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text));
}

int GetComboSelection(HWND combo, int fallback) {
  const LRESULT sel = SendMessageW(combo, CB_GETCURSEL, 0, 0);
  return (sel == CB_ERR) ? fallback : static_cast<int>(sel);
}

void SetComboSelection(HWND combo, int index) {
  SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(index), 0);
}

void TrySetDarkTheme(HWND hwnd, const wchar_t* theme_name) {
  if (hwnd) {
    SetWindowTheme(hwnd, theme_name, nullptr);
  }
}

std::wstring FormatWin32Error(DWORD code) {
  wchar_t* buffer = nullptr;
  const DWORD flags =
      FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
  const DWORD len = FormatMessageW(flags, nullptr, code, 0, reinterpret_cast<LPWSTR>(&buffer), 0,
                                   nullptr);
  std::wstring msg = L"Error " + std::to_wstring(code);
  if (len > 0 && buffer != nullptr) {
    std::wstring text(buffer, len);
    while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n' || text.back() == L' ')) {
      text.pop_back();
    }
    if (!text.empty()) {
      msg += L": " + text;
    }
    LocalFree(buffer);
  }
  return msg;
}

}  // namespace

LauncherWindow::~LauncherWindow() {
  if (extractor_.IsRunning()) {
    extractor_.Cancel();
  }
  DestroyResources();
}

void LauncherWindow::AddControlTooltip(HWND ctrl, const wchar_t* text) {
  if (!tooltip_hwnd_ || !ctrl || !text) {
    return;
  }
  TTTOOLINFOW ti{};
  ti.cbSize = sizeof(ti);
  ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
  ti.hwnd = hwnd_;
  ti.uId = reinterpret_cast<UINT_PTR>(ctrl);
  ti.lpszText = const_cast<LPWSTR>(text);
  SendMessageW(tooltip_hwnd_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
}

void LauncherWindow::AddRectTooltip(UINT_PTR id, const RECT& rect, const wchar_t* text) {
  if (!tooltip_hwnd_ || !text) {
    return;
  }
  TTTOOLINFOW ti{};
  ti.cbSize = sizeof(ti);
  ti.uFlags = TTF_SUBCLASS;
  ti.hwnd = hwnd_;
  ti.uId = id;
  ti.rect = rect;
  ti.lpszText = const_cast<LPWSTR>(text);
  SendMessageW(tooltip_hwnd_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
}

int LauncherWindow::Scale(int logical_px) const {
  return MulDiv(logical_px, static_cast<int>(dpi_), 96);
}

RECT LauncherWindow::ScaleRect(int x, int y, int w, int h) const {
  RECT r{};
  r.left = Scale(x);
  r.top = Scale(y);
  r.right = Scale(x + w);
  r.bottom = Scale(y + h);
  return r;
}

void LauncherWindow::CreateFonts() {
  auto make_font = [this](int pt_height, int weight, const wchar_t* face) -> HFONT {
    const int pixel_height = -MulDiv(pt_height, static_cast<int>(dpi_), 72);
    return CreateFontW(pixel_height, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_SWISS, face);
  };

  font_title_ = make_font(12, FW_BOLD, L"Segoe UI Semibold");
  font_subtitle_ = make_font(8, FW_SEMIBOLD, L"Segoe UI Semibold");
  font_section_ = make_font(9, FW_BOLD, L"Segoe UI Semibold");
  font_body_ = make_font(8, FW_NORMAL, L"Segoe UI");
  font_body_bold_ = make_font(9, FW_SEMIBOLD, L"Segoe UI Semibold");
  font_small_ = make_font(8, FW_NORMAL, L"Segoe UI");
  font_button_ = make_font(9, FW_SEMIBOLD, L"Segoe UI Semibold");
  font_play_ = make_font(11, FW_BOLD, L"Segoe UI Semibold");
}

void LauncherWindow::CreateCompositedBackground() {
  const int w = Scale(kClientLogicalW);
  const int h = Scale(kClientLogicalH);

  HDC screen_dc = GetDC(hwnd_);
  composited_bg_dc_ = CreateCompatibleDC(screen_dc);
  composited_bg_bmp_ = CreateCompatibleBitmap(screen_dc, w, h);
  composited_bg_old_bmp_ = SelectObject(composited_bg_dc_, composited_bg_bmp_);
  ReleaseDC(hwnd_, screen_dc);

  Gdiplus::Graphics g(composited_bg_dc_);
  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
  g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
  g.SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);

  // Locate launcher_bg.jpg next to the executable, falling back to repo assets.
  std::vector<std::filesystem::path> candidates;
  if (!paths_.launcher_dir.empty()) {
    candidates.push_back(paths_.launcher_dir / "launcher_bg.jpg");
  }
  if (!paths_.repo_root.empty()) {
    candidates.push_back(paths_.repo_root / "launcher" / "assets" / "launcher_bg.jpg");
  }

  std::unique_ptr<Gdiplus::Bitmap> bg_image;
  std::error_code ec;
  for (const auto& candidate : candidates) {
    if (std::filesystem::is_regular_file(candidate, ec)) {
      auto img = std::unique_ptr<Gdiplus::Bitmap>(Gdiplus::Bitmap::FromFile(candidate.c_str(), FALSE));
      if (img && img->GetLastStatus() == Gdiplus::Ok && img->GetWidth() > 0 && img->GetHeight() > 0) {
        bg_image = std::move(img);
        break;
      }
    }
    ec.clear();
  }

  if (bg_image) {
    // Aspect-preserving centered cover fit.
    const double dst_w = static_cast<double>(w);
    const double dst_h = static_cast<double>(h);
    const double img_w = static_cast<double>(bg_image->GetWidth());
    const double img_h = static_cast<double>(bg_image->GetHeight());
    const double scale = std::max(dst_w / img_w, dst_h / img_h);
    const double src_w = dst_w / scale;
    const double src_h = dst_h / scale;
    const double src_x = (img_w - src_w) * 0.5;
    const double src_y = (img_h - src_h) * 0.5;

    g.DrawImage(bg_image.get(), Gdiplus::RectF(0.0f, 0.0f, static_cast<Gdiplus::REAL>(w),
                                               static_cast<Gdiplus::REAL>(h)),
                static_cast<Gdiplus::REAL>(src_x), static_cast<Gdiplus::REAL>(src_y),
                static_cast<Gdiplus::REAL>(src_w), static_cast<Gdiplus::REAL>(src_h),
                Gdiplus::UnitPixel);
  } else {
    // Crisp dark tactical HUD procedural backdrop when no custom launcher_bg.jpg is present.
    Gdiplus::LinearGradientBrush base_grad(
        Gdiplus::Point(0, 0), Gdiplus::Point(w, h),
        Gdiplus::Color(255, 22, 27, 35), Gdiplus::Color(255, 10, 13, 18));
    g.FillRectangle(&base_grad, 0, 0, w, h);

    // Subtle soft warm amber directional accent glow behind the left telemetry region.
    {
      Gdiplus::GraphicsPath glow_path;
      const Gdiplus::REAL gx = static_cast<Gdiplus::REAL>(Scale(-120));
      const Gdiplus::REAL gy = static_cast<Gdiplus::REAL>(Scale(160));
      const Gdiplus::REAL gw = static_cast<Gdiplus::REAL>(Scale(680));
      const Gdiplus::REAL gh = static_cast<Gdiplus::REAL>(Scale(620));
      glow_path.AddEllipse(gx, gy, gw, gh);
      Gdiplus::PathGradientBrush pgb(&glow_path);
      pgb.SetCenterColor(Gdiplus::Color(34, 224, 138, 46));
      Gdiplus::Color edge_colors[1] = {Gdiplus::Color(0, 224, 138, 46)};
      int count = 1;
      pgb.SetSurroundColors(edge_colors, &count);
      g.FillPath(&pgb, &glow_path);
    }

    // Subtle coordinate grid (32px logical spacing).
    {
      const int step = Scale(32);
      Gdiplus::Pen grid_pen(Gdiplus::Color(16, 130, 152, 184), 1.0f);
      for (int x = step; x < w; x += step) {
        g.DrawLine(&grid_pen, x, 0, x, h);
      }
      for (int y = step; y < h; y += step) {
        g.DrawLine(&grid_pen, 0, y, w, y);
      }
      Gdiplus::Pen major_pen(Gdiplus::Color(26, 160, 184, 214), 1.0f);
      for (int x = step * 4; x < w; x += step * 4) {
        g.DrawLine(&major_pen, x, 0, x, h);
      }
      for (int y = step * 4; y < h; y += step * 4) {
        g.DrawLine(&major_pen, 0, y, w, y);
      }
    }

    // Tactical HUD framing geometry: concentric telemetry rings & reticle ticks in lower-left open area.
    {
      const Gdiplus::REAL cx = static_cast<Gdiplus::REAL>(Scale(210));
      const Gdiplus::REAL cy = static_cast<Gdiplus::REAL>(Scale(368));
      Gdiplus::Pen ring_outer(Gdiplus::Color(36, 224, 138, 46), 1.25f);
      Gdiplus::Pen ring_mid(Gdiplus::Color(28, 128, 150, 182), 1.0f);
      Gdiplus::Pen ring_inner(Gdiplus::Color(22, 224, 138, 46), 1.0f);

      const Gdiplus::REAL r1 = static_cast<Gdiplus::REAL>(Scale(136));
      const Gdiplus::REAL r2 = static_cast<Gdiplus::REAL>(Scale(98));
      const Gdiplus::REAL r3 = static_cast<Gdiplus::REAL>(Scale(58));
      g.DrawArc(&ring_outer, cx - r1, cy - r1, r1 * 2.0f, r1 * 2.0f, 195.0f, 110.0f);
      g.DrawArc(&ring_outer, cx - r1, cy - r1, r1 * 2.0f, r1 * 2.0f, 20.0f, 95.0f);
      g.DrawEllipse(&ring_mid, cx - r2, cy - r2, r2 * 2.0f, r2 * 2.0f);
      g.DrawArc(&ring_inner, cx - r3, cy - r3, r3 * 2.0f, r3 * 2.0f, 125.0f, 250.0f);

      // Subtle crosshair ticks.
      const Gdiplus::REAL tick_gap = static_cast<Gdiplus::REAL>(Scale(16));
      const Gdiplus::REAL tick_len = static_cast<Gdiplus::REAL>(Scale(162));
      Gdiplus::Pen tick_pen(Gdiplus::Color(28, 148, 170, 202), 1.0f);
      g.DrawLine(&tick_pen, cx - tick_len, cy, cx - tick_gap, cy);
      g.DrawLine(&tick_pen, cx + tick_gap, cy, cx + tick_len, cy);
      g.DrawLine(&tick_pen, cx, cy - tick_len, cx, cy - tick_gap);
      g.DrawLine(&tick_pen, cx, cy + tick_gap, cx, cy + tick_len);

      // Diagonal accent lines framing the lower-left HUD zone.
      Gdiplus::Pen diag_pen(Gdiplus::Color(22, 224, 138, 46), 1.0f);
      g.DrawLine(&diag_pen, static_cast<Gdiplus::REAL>(Scale(16)),
                 static_cast<Gdiplus::REAL>(Scale(492)),
                 static_cast<Gdiplus::REAL>(Scale(92)),
                 static_cast<Gdiplus::REAL>(Scale(416)));
      g.DrawLine(&diag_pen, static_cast<Gdiplus::REAL>(Scale(312)),
                 static_cast<Gdiplus::REAL>(Scale(258)),
                 static_cast<Gdiplus::REAL>(Scale(388)),
                 static_cast<Gdiplus::REAL>(Scale(182)));

      // Crisp corner brackets in the bottom-right open area.
      Gdiplus::Pen bracket_pen(Gdiplus::Color(42, 224, 138, 46), 1.5f);
      const Gdiplus::REAL bx1 = static_cast<Gdiplus::REAL>(Scale(876));
      const Gdiplus::REAL by1 = static_cast<Gdiplus::REAL>(Scale(556));
      const Gdiplus::REAL bl = static_cast<Gdiplus::REAL>(Scale(18));
      g.DrawLine(&bracket_pen, bx1, by1, bx1 - bl, by1);
      g.DrawLine(&bracket_pen, bx1, by1, bx1, by1 - bl);
    }

    // Subtle scanline texture band across the top edge for mechanical polish.
    {
      Gdiplus::LinearGradientBrush top_accent(
          Gdiplus::Point(0, 0), Gdiplus::Point(w, 0),
          Gdiplus::Color(110, 224, 138, 46), Gdiplus::Color(0, 224, 138, 46));
      g.FillRectangle(&top_accent, 0, 0, w, Scale(2));
    }
  }

  // Soft subtle scrim ONLY behind the right control area (y <= 498),
  // keeping the left visual area and bottom-right corner clean and balanced.
  const Gdiplus::REAL scrim_x = static_cast<Gdiplus::REAL>(Scale(390));
  const Gdiplus::REAL scrim_w = static_cast<Gdiplus::REAL>(w) - scrim_x;
  const Gdiplus::REAL scrim_h = static_cast<Gdiplus::REAL>(Scale(498));
  Gdiplus::LinearGradientBrush right_scrim(
      Gdiplus::PointF(scrim_x, 0.0f), Gdiplus::PointF(static_cast<Gdiplus::REAL>(w), 0.0f),
      Gdiplus::Color(0, 8, 11, 16), Gdiplus::Color(92, 8, 11, 16));
  g.FillRectangle(&right_scrim, scrim_x, 0.0f, scrim_w, scrim_h);

  // Soft vertical fade at the bottom of the right scrim so there is no hard edge.
  const Gdiplus::REAL fade_top = static_cast<Gdiplus::REAL>(Scale(468));
  const Gdiplus::REAL fade_h = static_cast<Gdiplus::REAL>(Scale(34));
  Gdiplus::LinearGradientBrush scrim_fade_clear(
      Gdiplus::PointF(0.0f, fade_top), Gdiplus::PointF(0.0f, fade_top + fade_h),
      Gdiplus::Color(0, 8, 11, 16), Gdiplus::Color(0, 8, 11, 16));
  (void)scrim_fade_clear;

  // --- Top-Left Minimal Header Badge ---
  FillAndStrokeRoundRect(g, static_cast<Gdiplus::REAL>(Scale(kBadgeX)),
                         static_cast<Gdiplus::REAL>(Scale(kBadgeY)),
                         static_cast<Gdiplus::REAL>(Scale(kBadgeW)),
                         static_cast<Gdiplus::REAL>(Scale(kBadgeH)),
                         static_cast<Gdiplus::REAL>(Scale(7)),
                         Gdiplus::Color(186, 14, 18, 24),
                         Gdiplus::Color(110, 224, 138, 46), 1.0f);
  // Thin 3px amber bar on left edge of badge.
  {
    Gdiplus::GraphicsPath accent_path;
    BuildRoundedRectPath(accent_path, static_cast<Gdiplus::REAL>(Scale(kBadgeX) + 1),
                         static_cast<Gdiplus::REAL>(Scale(kBadgeY) + 5),
                         static_cast<Gdiplus::REAL>(Scale(3)),
                         static_cast<Gdiplus::REAL>(Scale(kBadgeH) - 10),
                         static_cast<Gdiplus::REAL>(Scale(1)));
    Gdiplus::SolidBrush amber_brush(ToGdipColor(kColorAccent, 245));
    g.FillPath(&amber_brush, &accent_path);
  }

  // --- Compact Credits Card (upper-left panel) ---
  FillAndStrokeRoundRect(g, static_cast<Gdiplus::REAL>(Scale(kCreditsX)),
                         static_cast<Gdiplus::REAL>(Scale(kCreditsY)),
                         static_cast<Gdiplus::REAL>(Scale(kCreditsW)),
                         static_cast<Gdiplus::REAL>(Scale(kCreditsH)),
                         static_cast<Gdiplus::REAL>(Scale(8)),
                         Gdiplus::Color(182, 14, 18, 24),
                         Gdiplus::Color(105, 62, 74, 92), 1.0f);

  // --- Bottom-Left Compact Engine / Config Pill ---
  FillAndStrokeRoundRect(g, static_cast<Gdiplus::REAL>(Scale(kFooterPillX)),
                         static_cast<Gdiplus::REAL>(Scale(kFooterPillY)),
                         static_cast<Gdiplus::REAL>(Scale(kFooterPillW)),
                         static_cast<Gdiplus::REAL>(Scale(kFooterPillH)),
                         static_cast<Gdiplus::REAL>(Scale(8)),
                         Gdiplus::Color(188, 14, 18, 24),
                         Gdiplus::Color(100, 62, 74, 92), 1.0f);

  // --- Card 1: GAME FILES ---
  FillAndStrokeRoundRect(g, static_cast<Gdiplus::REAL>(Scale(kRightColX)),
                         static_cast<Gdiplus::REAL>(Scale(kCard1Y)),
                         static_cast<Gdiplus::REAL>(Scale(kRightColW)),
                         static_cast<Gdiplus::REAL>(Scale(kCard1H)),
                         static_cast<Gdiplus::REAL>(Scale(10)),
                         Gdiplus::Color(218, 15, 19, 26),
                         Gdiplus::Color(165, 62, 74, 92), 1.0f);

  // Edit box frame inside Card 1.
  FillAndStrokeRoundRect(g, static_cast<Gdiplus::REAL>(Scale(442)),
                         static_cast<Gdiplus::REAL>(Scale(75)),
                         static_cast<Gdiplus::REAL>(Scale(446)),
                         static_cast<Gdiplus::REAL>(Scale(26)),
                         static_cast<Gdiplus::REAL>(Scale(6)),
                         ToGdipColor(kColorEditBg, 245),
                         ToGdipColor(kColorEditBorder, 210), 1.0f);

  // --- Card 2: GRAPHICS & DISPLAY ---
  FillAndStrokeRoundRect(g, static_cast<Gdiplus::REAL>(Scale(kRightColX)),
                         static_cast<Gdiplus::REAL>(Scale(kCard2Y)),
                         static_cast<Gdiplus::REAL>(Scale(kRightColW)),
                         static_cast<Gdiplus::REAL>(Scale(kCard2H)),
                         static_cast<Gdiplus::REAL>(Scale(10)),
                         Gdiplus::Color(218, 15, 19, 26),
                         Gdiplus::Color(165, 62, 74, 92), 1.0f);

  // Subtle horizontal divider above checkboxes.
  {
    Gdiplus::Pen div_pen(Gdiplus::Color(135, 62, 74, 92), 1.0f);
    g.DrawLine(&div_pen, static_cast<Gdiplus::REAL>(Scale(442)),
               static_cast<Gdiplus::REAL>(Scale(408)),
               static_cast<Gdiplus::REAL>(Scale(888)),
               static_cast<Gdiplus::REAL>(Scale(408)));
  }

  // Static crisp GDI text painted onto the cached background.
  SetBkMode(composited_bg_dc_, TRANSPARENT);

  // Badge label
  SelectObject(composited_bg_dc_, font_section_);
  SetTextColor(composited_bg_dc_, kColorText);
  RECT badge_rc = ScaleRect(kBadgeX + 12, kBadgeY, kBadgeW - 18, kBadgeH);
  DrawTextW(composited_bg_dc_, L"AC: FOR ANSWER PC REMASTER LAUNCHER", -1, &badge_rc,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

  // Credits card header & rows
  SelectObject(composited_bg_dc_, font_section_);
  SetTextColor(composited_bg_dc_, kColorAccent);
  RECT cr_hdr = ScaleRect(28, 64, 374, 16);
  DrawTextW(composited_bg_dc_, L"CREDITS & FRAMEWORKS", -1, &cr_hdr,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

  struct CreditEntry {
    const wchar_t* name;
    const wchar_t* desc;
  };
  const CreditEntry kCredits[] = {
      {L"ReXGlue SDK v0.15.0", L" \u2014 Tom Clay (Xbox 360 Recompiler & Runtime)"},
      {L"Xenia Project", L" \u2014 Ben Vanik & Contributors (Xenos GPU & VFS)"},
      {L"SDL3 \u2022 Dear ImGui \u2022 FFmpeg", L" \u2014 Input, Overlay & Media"},
      {L"SMAA (iryoku / J. Jimenez)", L" \u2014 Subpixel Morphological AA"},
      {L"DirectX 12 \u2022 LLVM/Clang", L" \u2014 D3D12 Backend & Toolchain"},
  };
  SelectObject(composited_bg_dc_, font_small_);
  for (int i = 0; i < 5; ++i) {
    RECT row_rc = ScaleRect(28, 84 + (i * 17), 374, 16);
    RECT measure_rc = row_rc;
    DrawTextW(composited_bg_dc_, kCredits[i].name, -1, &measure_rc,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);

    SetTextColor(composited_bg_dc_, kColorText);
    DrawTextW(composited_bg_dc_, kCredits[i].name, -1, &row_rc,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    RECT desc_rc{measure_rc.right, row_rc.top, row_rc.right, row_rc.bottom};
    if (desc_rc.left < desc_rc.right) {
      SetTextColor(composited_bg_dc_, kColorMuted);
      DrawTextW(composited_bg_dc_, kCredits[i].desc, -1, &desc_rc,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
  }

  // Card 1 section header
  SelectObject(composited_bg_dc_, font_section_);
  SetTextColor(composited_bg_dc_, kColorAccent);
  RECT c1_hdr = ScaleRect(442, 20, 240, 16);
  DrawTextW(composited_bg_dc_, L"GAME FILES", -1, &c1_hdr,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

  // Card 2 section header
  RECT c2_hdr = ScaleRect(442, 164, 260, 16);
  DrawTextW(composited_bg_dc_, L"GRAPHICS & DISPLAY", -1, &c2_hdr,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

  // Card 2 row labels
  const wchar_t* row_labels[] = {
      L"Internal Resolution",
      L"Anti-Aliasing",
      L"Ambient Occlusion",
      L"Shading Model",
      L"Shadow Resolution",
      L"Depth of Field",
      L"Anisotropic Filtering",
  };
  SelectObject(composited_bg_dc_, font_body_);
  SetTextColor(composited_bg_dc_, kColorText);
  for (int i = 0; i < 7; ++i) {
    RECT lbl_rc = ScaleRect(442, kGraphicsRowY0 + (kGraphicsRowStep * i), 184, 22);
    DrawTextW(composited_bg_dc_, row_labels[i], -1, &lbl_rc,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  }
}

void LauncherWindow::DestroyResources() {
  if (composited_bg_dc_) {
    if (composited_bg_old_bmp_) {
      SelectObject(composited_bg_dc_, composited_bg_old_bmp_);
      composited_bg_old_bmp_ = nullptr;
    }
    DeleteDC(composited_bg_dc_);
    composited_bg_dc_ = nullptr;
  }
  if (composited_bg_bmp_) {
    DeleteObject(composited_bg_bmp_);
    composited_bg_bmp_ = nullptr;
  }

  auto del_obj = [](auto& obj) {
    if (obj) {
      DeleteObject(obj);
      obj = nullptr;
    }
  };
  del_obj(bg_brush_);
  del_obj(card_brush_);
  del_obj(edit_brush_);
  del_obj(card_border_pen_);
  del_obj(edit_border_pen_);

  del_obj(font_title_);
  del_obj(font_subtitle_);
  del_obj(font_section_);
  del_obj(font_body_);
  del_obj(font_body_bold_);
  del_obj(font_small_);
  del_obj(font_button_);
  del_obj(font_play_);
}

void LauncherWindow::EnableDarkTitleBar() {
  BOOL dark = TRUE;
  if (FAILED(DwmSetWindowAttribute(hwnd_, kDwmwaUseImmersiveDarkMode, &dark, sizeof(dark)))) {
    DwmSetWindowAttribute(hwnd_, kDwmwaUseImmersiveDarkModeFallback, &dark, sizeof(dark));
  }
}

bool LauncherWindow::Create(HINSTANCE instance) {
  instance_ = instance;

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = &LauncherWindow::WindowProc;
  wc.hInstance = instance_;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
  wc.hbrBackground = nullptr;
  wc.lpszClassName = kWindowClassName;
  RegisterClassExW(&wc);

  HDC screen_dc = GetDC(nullptr);
  if (screen_dc) {
    dpi_ = static_cast<UINT>(GetDeviceCaps(screen_dc, LOGPIXELSY));
    ReleaseDC(nullptr, screen_dc);
  }
  if (dpi_ == 0) {
    dpi_ = 96;
  }

  constexpr DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
  RECT desired{0, 0, Scale(kClientLogicalW), Scale(kClientLogicalH)};
  AdjustWindowRectExForDpi(&desired, kStyle, FALSE, 0, dpi_);
  const int win_w = desired.right - desired.left;
  const int win_h = desired.bottom - desired.top;

  RECT work_area{};
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work_area, 0);
  const int pos_x = work_area.left + ((work_area.right - work_area.left) - win_w) / 2;
  const int pos_y = work_area.top + ((work_area.bottom - work_area.top) - win_h) / 2;

  hwnd_ = CreateWindowExW(0, kWindowClassName, kWindowTitle, kStyle, pos_x, pos_y, win_w, win_h,
                          nullptr, nullptr, instance_, this);
  return hwnd_ != nullptr;
}

void LauncherWindow::Show(int cmd_show) {
  if (!hwnd_) {
    return;
  }
  ShowWindow(hwnd_, cmd_show);
  UpdateWindow(hwnd_);
}

LRESULT CALLBACK LauncherWindow::WindowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  LauncherWindow* self = nullptr;
  if (msg == WM_NCCREATE) {
    auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lparam);
    self = static_cast<LauncherWindow*>(cs->lpCreateParams);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    self->hwnd_ = hwnd;
  } else {
    self = reinterpret_cast<LauncherWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  }
  if (self) {
    return self->HandleMessage(msg, wparam, lparam);
  }
  return DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT CALLBACK LauncherWindow::ButtonSubclassProc(HWND hwnd,
                                                    UINT msg,
                                                    WPARAM wparam,
                                                    LPARAM lparam,
                                                    UINT_PTR subclass_id,
                                                    DWORD_PTR ref_data) {
  auto* self = reinterpret_cast<LauncherWindow*>(ref_data);
  if (self) {
    switch (msg) {
      case WM_MOUSEMOVE:
        if (self->hovered_button_ != hwnd) {
          HWND prev = self->hovered_button_;
          self->hovered_button_ = hwnd;
          if (prev) {
            InvalidateRect(prev, nullptr, FALSE);
          }
          TRACKMOUSEEVENT tme{};
          tme.cbSize = sizeof(tme);
          tme.dwFlags = TME_LEAVE;
          tme.hwndTrack = hwnd;
          TrackMouseEvent(&tme);
          InvalidateRect(hwnd, nullptr, FALSE);
        }
        break;
      case WM_MOUSELEAVE:
        if (self->hovered_button_ == hwnd) {
          self->hovered_button_ = nullptr;
          InvalidateRect(hwnd, nullptr, FALSE);
        }
        break;
      case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, &LauncherWindow::ButtonSubclassProc, subclass_id);
        break;
      default:
        break;
    }
  }
  return DefSubclassProc(hwnd, msg, wparam, lparam);
}

LRESULT LauncherWindow::HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam) {
  switch (msg) {
    case WM_CREATE:
      OnCreate();
      return 0;

    case WM_DESTROY:
      OnDestroy();
      PostQuitMessage(0);
      return 0;

    case WM_ERASEBKGND:
      return 1;

    case WM_PAINT:
      OnPaint();
      return 0;

    case WM_DRAWITEM:
      OnDrawItem(reinterpret_cast<const DRAWITEMSTRUCT*>(lparam));
      return TRUE;

    case WM_COMMAND:
      OnCommand(LOWORD(wparam), HIWORD(wparam));
      return 0;

    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
      return reinterpret_cast<LRESULT>(
          OnCtlColor(reinterpret_cast<HDC>(wparam), reinterpret_cast<HWND>(lparam), msg));

    case kMsgExtractProgress: {
      std::unique_ptr<std::string> line(reinterpret_cast<std::string*>(lparam));
      if (line) {
        OnExtractProgress(*line);
      }
      return 0;
    }

    case kMsgExtractComplete: {
      std::unique_ptr<ExtractResult> result(reinterpret_cast<ExtractResult*>(lparam));
      if (result) {
        OnExtractComplete(*result);
      }
      return 0;
    }

    default:
      break;
  }
  return DefWindowProcW(hwnd_, msg, wparam, lparam);
}

void LauncherWindow::OnCreate() {
  const UINT win_dpi = GetDpiForWindow(hwnd_);
  if (win_dpi > 0) {
    dpi_ = win_dpi;
  }

  bg_brush_ = CreateSolidBrush(kColorBg);
  card_brush_ = CreateSolidBrush(kColorCardBg);
  edit_brush_ = CreateSolidBrush(kColorEditBg);
  card_border_pen_ = CreatePen(PS_SOLID, 1, kColorCardBorder);
  edit_border_pen_ = CreatePen(PS_SOLID, 1, kColorEditBorder);

  CreateFonts();
  EnableDarkTitleBar();

  // Discover workspace/install paths and load saved config.
  paths_ = DiscoverPaths();
  std::error_code ec;
  acfa_exe_exists_ = !paths_.acfa_exe.empty() && std::filesystem::is_regular_file(paths_.acfa_exe, ec);
  ec.clear();
  rexglue_exe_exists_ =
      !paths_.rexglue_exe.empty() && std::filesystem::is_regular_file(paths_.rexglue_exe, ec);

  settings_ = LoadSettings(paths_.acfa_toml, paths_.f6_settings_ini);
  gpu_info_ = ProbePrimaryGpu();
  settings_.ssaa_auto_resolved_step = RecommendAutoSsaaStep(
      settings_.resolution_scale, gpu_info_.dedicated_vram_mb, settings_.ssaa_calibrated_step);

  if (acfa_exe_exists_) {
    footer_engine_text_ = L"Engine: acfa.exe ready";
  } else {
    footer_engine_text_ = L"acfa.exe not found \u2014 build project first";
  }
  footer_config_text_ =
      L"Config: " + Utf8ToWide(PathToUtf8ForwardSlash(paths_.f6_settings_ini));

  CreateCompositedBackground();
  BuildControls();
  ApplySettingsToControls(settings_);
  UpdateFooterSummary();
  RefreshValidation();
}

void LauncherWindow::OnDestroy() {
  if (extractor_.IsRunning()) {
    extractor_.Cancel();
  }
  DestroyResources();
}

void LauncherWindow::BuildControls() {
  auto make_btn = [this](WORD id, const wchar_t* text, int x, int y, int w, int h) -> HWND {
    HWND btn = CreateWindowExW(0, L"BUTTON", text,
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, Scale(x),
                               Scale(y), Scale(w), Scale(h), hwnd_,
                               reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), instance_,
                               nullptr);
    SetWindowSubclass(btn, &LauncherWindow::ButtonSubclassProc, kButtonSubclassId,
                      reinterpret_cast<DWORD_PTR>(this));
    return btn;
  };

  auto make_combo = [this](WORD id, int x, int y, int w, int drop_h) -> HWND {
    HWND combo = CreateWindowExW(0, L"COMBOBOX", L"",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
                                 Scale(x), Scale(y), Scale(w), Scale(drop_h), hwnd_,
                                 reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), instance_,
                                 nullptr);
    SendMessageW(combo, WM_SETFONT, reinterpret_cast<WPARAM>(font_body_), TRUE);
    TrySetDarkTheme(combo, L"DarkMode_CFD");
    return combo;
  };

  auto make_check = [this](WORD id, const wchar_t* text, int x, int y, int w, int h) -> HWND {
    HWND chk = CreateWindowExW(0, L"BUTTON", text,
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, Scale(x),
                               Scale(y), Scale(w), Scale(h), hwnd_,
                               reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), instance_,
                               nullptr);
    SetWindowSubclass(chk, &LauncherWindow::ButtonSubclassProc, kButtonSubclassId,
                      reinterpret_cast<DWORD_PTR>(this));
    return chk;
  };

  // --- Card 1: GAME FILES ---
  edit_game_path_ = CreateWindowExW(
      0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, Scale(449),
      Scale(79), Scale(432), Scale(18), hwnd_,
      reinterpret_cast<HMENU>(static_cast<UINT_PTR>(kIdEditGamePath)), instance_, nullptr);
  SendMessageW(edit_game_path_, WM_SETFONT, reinterpret_cast<WPARAM>(font_body_), TRUE);
  TrySetDarkTheme(edit_game_path_, L"DarkMode_CFD");

  btn_browse_iso_ = make_btn(kIdBtnBrowseIso, L"Browse ISO / XISO...", 442, 108, 158, 28);
  btn_browse_folder_ = make_btn(kIdBtnBrowseFolder, L"Browse Folder...", 608, 108, 134, 28);
  btn_extract_ = make_btn(kIdBtnExtract, L"Extract ISO...", 750, 108, 138, 28);

  // --- Card 2: GRAPHICS & DISPLAY ---
  combo_resolution_ = make_combo(kIdComboResolution, 632, kGraphicsRowY0 + (kGraphicsRowStep * 0), 256, 220);
  AddComboItem(combo_resolution_, L"720p (1x Native)");
  AddComboItem(combo_resolution_, L"1280x800 (Steam Deck)");
  AddComboItem(combo_resolution_, L"900p (1.25x)");
  AddComboItem(combo_resolution_, L"1080p (1.5x)");
  AddComboItem(combo_resolution_, L"1440p (2x)");
  AddComboItem(combo_resolution_, L"2160p / 4K (3x)");

  combo_aa_ = make_combo(kIdComboAa, 632, kGraphicsRowY0 + (kGraphicsRowStep * 1), 256, 220);
  AddComboItem(combo_aa_, L"Original (2x MSAA)");
  AddComboItem(combo_aa_, L"FXAA");
  AddComboItem(combo_aa_, L"SMAA");
  AddComboItem(combo_aa_, L"SSAA (1.25x)");
  AddComboItem(combo_aa_, L"SSAA (1.5x)");
  AddComboItem(combo_aa_, L"SSAA (2x)");
  AddComboItem(combo_aa_, L"SSAA (Auto)");

  combo_ao_ = make_combo(kIdComboAo, 632, kGraphicsRowY0 + (kGraphicsRowStep * 2), 256, 160);
  AddComboItem(combo_ao_, L"Original");
  AddComboItem(combo_ao_, L"Bitmask GTAO");

  combo_shading_ = make_combo(kIdComboShading, 632, kGraphicsRowY0 + (kGraphicsRowStep * 3), 256, 160);
  AddComboItem(combo_shading_, L"Original (Unnormalized Phong)");
  AddComboItem(combo_shading_, L"GGX Diffuse/Specular");

  combo_shadow_res_ = make_combo(kIdComboShadowRes, 632, kGraphicsRowY0 + (kGraphicsRowStep * 4), 256, 160);
  AddComboItem(combo_shadow_res_, L"Original (1920x1920)");
  AddComboItem(combo_shadow_res_, L"2x (3840x3840)");

  combo_dof_ = make_combo(kIdComboDof, 632, kGraphicsRowY0 + (kGraphicsRowStep * 5), 256, 160);
  AddComboItem(combo_dof_, L"On");
  AddComboItem(combo_dof_, L"Off");

  combo_aniso_ = make_combo(kIdComboAniso, 632, kGraphicsRowY0 + (kGraphicsRowStep * 6), 256, 160);
  AddComboItem(combo_aniso_, L"Off");
  AddComboItem(combo_aniso_, L"4x");
  AddComboItem(combo_aniso_, L"8x");
  AddComboItem(combo_aniso_, L"16x");

  check_vsync_ = make_check(kIdCheckVsync, L"VSync", 442, 418, 68, 22);
  check_pcss_ = make_check(kIdCheckPcss, L"NVIDIA PCSS Shadows", 516, 418, 160, 22);
  check_volfog_ = make_check(kIdCheckVolfog, L"Volumetric Fog (Experimental)", 682, 418, 208, 22);

  // --- Hover Tooltips for all Graphics Options ---
  tooltip_hwnd_ = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
                                  WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, CW_USEDEFAULT,
                                  CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hwnd_, nullptr,
                                  instance_, nullptr);
  if (tooltip_hwnd_) {
    TrySetDarkTheme(tooltip_hwnd_, L"DarkMode_Explorer");
    SendMessageW(tooltip_hwnd_, TTM_SETMAXTIPWIDTH, 0, Scale(340));
    SendMessageW(tooltip_hwnd_, TTM_SETDELAYTIME, TTDT_INITIAL, 250);
    SendMessageW(tooltip_hwnd_, TTM_SETDELAYTIME, TTDT_AUTOPOP, 16000);
    SendMessageW(tooltip_hwnd_, TTM_SETDELAYTIME, TTDT_RESHOW, 100);

    constexpr const wchar_t* kTipResolution =
        L"Renders the game internally before scaling to your display.\n"
        L"\u2022 720p (1x Native): Original Xbox 360 resolution; lowest GPU load.\n"
        L"\u2022 1280x800 (Steam Deck): 16:10 display output with crisp 1x1.25 internal res.\n"
        L"\u2022 900p (1.25x): Subtle sharpness boost with low GPU overhead.\n"
        L"\u2022 1080p (1.5x): Great balance for 1080p monitors.\n"
        L"\u2022 1440p (2x): Sharp image with great performance (Recommended).\n"
        L"\u2022 2160p / 4K (3x): Ultra-crisp detail and edges; highest GPU load.";
    constexpr const wchar_t* kTipAa =
        L"Smooths jagged edges on mechs, geometry, and fine silhouettes.\n"
        L"\u2022 Original (2x MSAA): Native Xbox 360 hardware AA with zero blur.\n"
        L"\u2022 FXAA: Fast full-screen edge smoothing with slight softness.\n"
        L"\u2022 SMAA: High-quality pre-HUD edge smoothing that keeps textures sharp.\n"
        L"\u2022 SSAA (1.25x / 1.5x / 2x): True supersampling above base res with linear-light Lanczos2 downsampling.\n"
        L"\u2022 SSAA (Auto): Uses saved F6 GPU headroom calibration, or your GPU VRAM tier as fallback.";
    constexpr const wchar_t* kTipAo =
        L"Adds realistic soft contact shading in crevices, joints, and corners.\n"
        L"\u2022 Original: Vanilla Xbox 360 lighting with no extra AO pass.\n"
        L"\u2022 Bitmask GTAO: Full-resolution ambient occlusion for richer depth and mech grounding.";
    constexpr const wchar_t* kTipShading =
        L"Controls how light reflects off armor, mechs, and environments.\n"
        L"\u2022 Original (Unnormalized Phong): Classic Xbox 360 specular highlights.\n"
        L"\u2022 GGX Diffuse/Specular: Physically-based lighting with realistic metallic sheen and softer falloff.";
    constexpr const wchar_t* kTipShadowRes =
        L"Controls the sharpness of real-time sun shadow maps.\n"
        L"\u2022 Original (1920x1920): Authentic Xbox 360 shadow atlas resolution.\n"
        L"\u2022 2x (3840x3840): 4x more shadow detail for cleaner, less pixelated edges.";
    constexpr const wchar_t* kTipDof =
        L"Cinematic camera focus blur and heat-haze mirage effect.\n"
        L"\u2022 On: Keeps the original Xbox 360 cinematic blur and mirage.\n"
        L"\u2022 Off: Keeps distant horizons, Arms Forts, and targets razor-sharp.";
    constexpr const wchar_t* kTipAniso =
        L"Sharpens ground, road, and armor textures viewed at steep angles.\n"
        L"\u2022 Off: Vanilla filtering (blurrier surfaces at a distance).\n"
        L"\u2022 4x / 8x / 16x: Progressively crisper angled textures; 16x is virtually free on modern GPUs.";
    constexpr const wchar_t* kTipVsync =
        L"Syncs frame delivery to your monitor's refresh rate to prevent screen tearing. "
        L"Turn off for slightly lower input latency.";
    constexpr const wchar_t* kTipPcss =
        L"Percentage-Closer Soft Shadows: softens shadow edges naturally with distance "
        L"from the caster for realistic sunlight. Moderate GPU cost.";
    constexpr const wchar_t* kTipVolfog =
        L"Experimental volumetric atmosphere with real-time sun light shafts and aerial depth. "
        L"Higher GPU cost and still under active development.";

    AddControlTooltip(combo_resolution_, kTipResolution);
    AddControlTooltip(combo_aa_, kTipAa);
    AddControlTooltip(combo_ao_, kTipAo);
    AddControlTooltip(combo_shading_, kTipShading);
    AddControlTooltip(combo_shadow_res_, kTipShadowRes);
    AddControlTooltip(combo_dof_, kTipDof);
    AddControlTooltip(combo_aniso_, kTipAniso);

    const wchar_t* label_tips[] = {
        kTipResolution, kTipAa, kTipAo, kTipShading, kTipShadowRes, kTipDof, kTipAniso,
    };
    for (int i = 0; i < 7; ++i) {
      AddRectTooltip(static_cast<UINT_PTR>(2000 + i),
                     ScaleRect(442, kGraphicsRowY0 + (kGraphicsRowStep * i), 184, 22),
                     label_tips[i]);
    }

    AddControlTooltip(check_vsync_, kTipVsync);
    AddControlTooltip(check_pcss_, kTipPcss);
    AddControlTooltip(check_volfog_, kTipVolfog);
  }

  // --- Action Row ---
  btn_save_ = make_btn(kIdBtnSave, L"Save Config", 426, kActionRowY, 152, kActionRowH);
  btn_play_ = make_btn(kIdBtnPlay, L"PLAY", 588, kActionRowY, 316, kActionRowH);
}

void LauncherWindow::ApplySettingsToControls(const LauncherSettings& settings) {
  updating_path_text_ = true;
  SetWindowTextW(edit_game_path_, Utf8ToWide(settings.game_root).c_str());
  updating_path_text_ = false;

  int res_idx = 4;
  switch (settings.resolution_scale) {
    case ResolutionScale::k720p_1x:
      res_idx = 0;
      break;
    case ResolutionScale::k800p_SteamDeck:
      res_idx = 1;
      break;
    case ResolutionScale::k900p_1_25x:
      res_idx = 2;
      break;
    case ResolutionScale::k1080p_1_5x:
      res_idx = 3;
      break;
    case ResolutionScale::k1440p_2x:
      res_idx = 4;
      break;
    case ResolutionScale::k2160p_3x:
      res_idx = 5;
      break;
  }
  SetComboSelection(combo_resolution_, res_idx);

  int aa_idx = 0;
  switch (settings.aa_mode) {
    case AaMode::kMsaaOriginal:
      aa_idx = 0;
      break;
    case AaMode::kFxaa:
      aa_idx = 1;
      break;
    case AaMode::kSmaa:
      aa_idx = 2;
      break;
    case AaMode::kSsaa125x:
      aa_idx = 3;
      break;
    case AaMode::kSsaa150x:
      aa_idx = 4;
      break;
    case AaMode::kSsaa200x:
      aa_idx = 5;
      break;
    case AaMode::kSsaaAuto:
      aa_idx = 6;
      break;
  }
  SetComboSelection(combo_aa_, aa_idx);

  SetComboSelection(combo_ao_, settings.ao_mode == AoMode::kBitmaskGtao ? 1 : 0);

  SetComboSelection(combo_shading_, settings.shading_model == ShadingModel::kGgx ? 1 : 0);

  SetComboSelection(combo_shadow_res_,
                    settings.shadow_resolution == ShadowResolution::k2x3840 ? 1 : 0);

  SetComboSelection(combo_dof_, settings.depth_of_field ? 0 : 1);

  int aniso_idx = 3;
  switch (settings.aniso_mode) {
    case AnisoMode::kOff:
      aniso_idx = 0;
      break;
    case AnisoMode::k4x:
      aniso_idx = 1;
      break;
    case AnisoMode::k8x:
      aniso_idx = 2;
      break;
    case AnisoMode::k16x:
      aniso_idx = 3;
      break;
  }
  SetComboSelection(combo_aniso_, aniso_idx);

  vsync_checked_ = settings.vsync;
  pcss_checked_ = settings.nvidia_pcss;
  volfog_checked_ = settings.volumetric_fog;
  InvalidateRect(check_vsync_, nullptr, FALSE);
  InvalidateRect(check_pcss_, nullptr, FALSE);
  InvalidateRect(check_volfog_, nullptr, FALSE);
}

LauncherSettings LauncherWindow::GatherSettingsFromControls() const {
  LauncherSettings out = settings_;
  const std::wstring path_w = GetControlText(edit_game_path_);
  out.game_root = PathToUtf8ForwardSlash(PathFromUtf8(WideToUtf8(path_w)));

  switch (GetComboSelection(combo_resolution_, 4)) {
    case 0:
      out.resolution_scale = ResolutionScale::k720p_1x;
      break;
    case 1:
      out.resolution_scale = ResolutionScale::k800p_SteamDeck;
      break;
    case 2:
      out.resolution_scale = ResolutionScale::k900p_1_25x;
      break;
    case 3:
      out.resolution_scale = ResolutionScale::k1080p_1_5x;
      break;
    case 5:
      out.resolution_scale = ResolutionScale::k2160p_3x;
      break;
    default:
      out.resolution_scale = ResolutionScale::k1440p_2x;
      break;
  }

  switch (GetComboSelection(combo_aa_, 0)) {
    case 1:
      out.aa_mode = AaMode::kFxaa;
      break;
    case 2:
      out.aa_mode = AaMode::kSmaa;
      break;
    case 3:
      out.aa_mode = AaMode::kSsaa125x;
      break;
    case 4:
      out.aa_mode = AaMode::kSsaa150x;
      break;
    case 5:
      out.aa_mode = AaMode::kSsaa200x;
      break;
    case 6:
      out.aa_mode = AaMode::kSsaaAuto;
      break;
    default:
      out.aa_mode = AaMode::kMsaaOriginal;
      break;
  }

  out.ssaa_auto_resolved_step = RecommendAutoSsaaStep(
      out.resolution_scale, gpu_info_.dedicated_vram_mb, settings_.ssaa_calibrated_step);

  out.ao_mode = GetComboSelection(combo_ao_, 1) == 1 ? AoMode::kBitmaskGtao : AoMode::kOriginal;

  out.shading_model =
      GetComboSelection(combo_shading_, 1) == 1 ? ShadingModel::kGgx : ShadingModel::kOriginalPhong;

  out.shadow_resolution = GetComboSelection(combo_shadow_res_, 1) == 1
                              ? ShadowResolution::k2x3840
                              : ShadowResolution::kOriginal1920;

  out.depth_of_field = GetComboSelection(combo_dof_, 0) == 0;

  switch (GetComboSelection(combo_aniso_, 3)) {
    case 0:
      out.aniso_mode = AnisoMode::kOff;
      break;
    case 1:
      out.aniso_mode = AnisoMode::k4x;
      break;
    case 2:
      out.aniso_mode = AnisoMode::k8x;
      break;
    default:
      out.aniso_mode = AnisoMode::k16x;
      break;
  }

  out.vsync = vsync_checked_;
  out.nvidia_pcss = pcss_checked_;
  out.volumetric_fog = volfog_checked_;
  return out;
}

void LauncherWindow::RefreshValidation() {
  const std::wstring path_w = GetControlText(edit_game_path_);
  const std::filesystem::path source_path = PathFromUtf8(WideToUtf8(path_w));

  if (path_w.empty()) {
    validation_ = ValidationResult{};
    SetStatusText(L"Select AC:FA ISO, XISO, or Folder",
                  L"Choose your legally owned Armored Core: For Answer disc image or extracted folder.",
                  kColorStatusWarn);
  } else {
    validation_ = ValidateGameSource(source_path);
    if (validation_.valid) {
      SetStatusText(Utf8ToWide(validation_.status_title), Utf8ToWide(validation_.status_detail),
                    kColorStatusReady);
    } else {
      const std::wstring title = validation_.status_title.empty()
                                     ? L"Invalid Game Files"
                                     : Utf8ToWide(validation_.status_title);
      const std::wstring detail = validation_.status_detail.empty()
                                      ? L"Expected an Xbox 360 ISO/XISO or extracted folder with default.xex."
                                      : Utf8ToWide(validation_.status_detail);
      SetStatusText(title, detail, kColorStatusInvalid);
    }
  }

  RefreshExtractButtonState();
}

void LauncherWindow::UpdateFooterSummary() {
  if (!combo_resolution_ || !combo_aa_) {
    return;
  }
  const LauncherSettings cur = GatherSettingsFromControls();
  if (IsSsaaMode(cur.aa_mode)) {
    const EffectiveResolution eff = ComputeEffectiveResolution(
        cur.resolution_scale, cur.aa_mode, cur.ssaa_auto_resolved_step);
    auto step_label = [](AaMode mode) -> const wchar_t* {
      switch (mode) {
        case AaMode::kSsaa125x:
          return L"1.25x";
        case AaMode::kSsaa150x:
          return L"1.5x";
        case AaMode::kSsaa200x:
          return L"2x";
        default:
          return L"1.5x";
      }
    };
    if (cur.aa_mode == AaMode::kSsaaAuto) {
      footer_config_text_ = L"SSAA Auto (" + std::wstring(step_label(cur.ssaa_auto_resolved_step)) +
                            L") -> " + std::to_wstring(eff.width) + L"x" +
                            std::to_wstring(eff.height);
      if (eff.clamped) {
        footer_config_text_ += L" (4x max)";
      }
      if (settings_.ssaa_calibrated_step > 0) {
        footer_config_text_ += L" | F6 Calibrated";
      } else if (gpu_info_.valid && !gpu_info_.name.empty()) {
        footer_config_text_ += L" | " + Utf8ToWide(gpu_info_.name);
      }
    } else {
      footer_config_text_ = L"SSAA " + std::wstring(step_label(cur.aa_mode)) + L" -> " +
                            std::to_wstring(eff.width) + L"x" + std::to_wstring(eff.height) +
                            (eff.clamped ? L" (4x max)" : L" (Lanczos2)");
    }
  } else {
    footer_config_text_ =
        L"Config: " + Utf8ToWide(PathToUtf8ForwardSlash(paths_.f6_settings_ini));
  }
  InvalidateRectLogical(kFooterPillX, kFooterPillY, kFooterPillW, kFooterPillH);
}

void LauncherWindow::RefreshExtractButtonState() {
  if (!btn_extract_) {
    return;
  }
  if (is_extracting_) {
    SetWindowTextW(btn_extract_, L"Cancel Extract");
    EnableWindow(btn_extract_, TRUE);
  } else {
    SetWindowTextW(btn_extract_, L"Extract ISO...");
    const bool can_extract = validation_.valid && validation_.IsDiscImage() && rexglue_exe_exists_;
    EnableWindow(btn_extract_, can_extract ? TRUE : FALSE);
  }
  InvalidateRect(btn_extract_, nullptr, FALSE);
}

void LauncherWindow::SetBusyState(bool busy) {
  is_extracting_ = busy;
  EnableWindow(edit_game_path_, busy ? FALSE : TRUE);
  EnableWindow(btn_browse_iso_, busy ? FALSE : TRUE);
  EnableWindow(btn_browse_folder_, busy ? FALSE : TRUE);
  EnableWindow(btn_save_, busy ? FALSE : TRUE);
  EnableWindow(btn_play_, busy ? FALSE : TRUE);
  EnableWindow(check_vsync_, busy ? FALSE : TRUE);
  EnableWindow(check_pcss_, busy ? FALSE : TRUE);
  EnableWindow(check_volfog_, busy ? FALSE : TRUE);
  RefreshExtractButtonState();
  InvalidateRect(btn_browse_iso_, nullptr, FALSE);
  InvalidateRect(btn_browse_folder_, nullptr, FALSE);
  InvalidateRect(btn_save_, nullptr, FALSE);
  InvalidateRect(btn_play_, nullptr, FALSE);
  InvalidateRect(check_vsync_, nullptr, FALSE);
  InvalidateRect(check_pcss_, nullptr, FALSE);
  InvalidateRect(check_volfog_, nullptr, FALSE);
}

void LauncherWindow::SetStatusText(const std::wstring& title,
                                   const std::wstring& detail,
                                   COLORREF dot_color) {
  status_title_ = title;
  status_detail_ = detail;
  status_dot_color_ = dot_color;
  InvalidateCard1Status();
}

void LauncherWindow::InvalidateCard1Status() {
  InvalidateRectLogical(440, 34, 454, 40);
}

void LauncherWindow::InvalidateRectLogical(int x, int y, int w, int h) {
  if (!hwnd_) {
    return;
  }
  RECT r = ScaleRect(x, y, w, h);
  InvalidateRect(hwnd_, &r, FALSE);
}

void LauncherWindow::OnPaint() {
  PAINTSTRUCT ps{};
  HDC hdc = BeginPaint(hwnd_, &ps);
  RECT client{};
  GetClientRect(hwnd_, &client);

  // Double-buffer to keep painting flicker-free.
  HDC mem_dc = CreateCompatibleDC(hdc);
  HBITMAP mem_bmp = CreateCompatibleBitmap(hdc, client.right, client.bottom);
  HGDIOBJ old_bmp = SelectObject(mem_dc, mem_bmp);

  // Blit cached wallpaper + frosted glass panels.
  if (composited_bg_dc_) {
    BitBlt(mem_dc, 0, 0, client.right, client.bottom, composited_bg_dc_, 0, 0, SRCCOPY);
  } else {
    FillRect(mem_dc, &client, bg_brush_);
  }

  SetBkMode(mem_dc, TRANSPARENT);

  // --- Dynamic Card 1 Status ---
  DrawFilledCircle(mem_dc, Scale(447), Scale(46), Scale(5), status_dot_color_);

  SelectObject(mem_dc, font_body_bold_);
  SetTextColor(mem_dc, kColorText);
  RECT st_title_rc = ScaleRect(460, 37, 430, 18);
  DrawTextW(mem_dc, status_title_.c_str(), -1, &st_title_rc,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

  SelectObject(mem_dc, font_small_);
  SetTextColor(mem_dc, kColorMuted);
  RECT st_detail_rc = ScaleRect(460, 55, 430, 16);
  DrawTextW(mem_dc, status_detail_.c_str(), -1, &st_detail_rc,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

  // --- Dynamic Bottom-Left Engine / Config Pill Text ---
  SelectObject(mem_dc, font_small_);
  SetTextColor(mem_dc, acfa_exe_exists_ ? kColorStatusReady : kColorStatusWarn);
  RECT eng_rc = ScaleRect(kFooterPillX + 12, kFooterPillY + 6, kFooterPillW - 24, 16);
  DrawTextW(mem_dc, footer_engine_text_.c_str(), -1, &eng_rc,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

  SetTextColor(mem_dc, kColorMuted);
  RECT cfg_rc = ScaleRect(kFooterPillX + 12, kFooterPillY + 22, kFooterPillW - 24, 16);
  DrawTextW(mem_dc, footer_config_text_.c_str(), -1, &cfg_rc,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

  BitBlt(hdc, 0, 0, client.right, client.bottom, mem_dc, 0, 0, SRCCOPY);
  SelectObject(mem_dc, old_bmp);
  DeleteObject(mem_bmp);
  DeleteDC(mem_dc);
  EndPaint(hwnd_, &ps);
}

void LauncherWindow::OnDrawItem(const DRAWITEMSTRUCT* dis) {
  if (!dis || dis->CtlType != ODT_BUTTON) {
    return;
  }

  const bool is_disabled = (dis->itemState & ODS_DISABLED) != 0;
  const bool is_pressed = (dis->itemState & ODS_SELECTED) != 0;
  const bool is_hovered = (!is_disabled && dis->hwndItem == hovered_button_);

  HDC hdc = dis->hDC;
  RECT rc = dis->rcItem;
  const int w = rc.right - rc.left;
  const int h = rc.bottom - rc.top;

  // Blit the exact underlying slice of the cached composited background
  // so rounded corners blend seamlessly into the frosted glass & wallpaper.
  if (composited_bg_dc_) {
    RECT parent_rc = rc;
    MapWindowPoints(dis->hwndItem, hwnd_, reinterpret_cast<POINT*>(&parent_rc), 2);
    BitBlt(hdc, rc.left, rc.top, w, h, composited_bg_dc_, parent_rc.left, parent_rc.top, SRCCOPY);
  } else {
    FillRect(hdc, &rc, card_brush_);
  }

  Gdiplus::Graphics g(hdc);
  g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

  // Custom dark-mode checkbox toggles.
  if (dis->CtlID == kIdCheckVsync || dis->CtlID == kIdCheckPcss || dis->CtlID == kIdCheckVolfog) {
    bool is_checked = false;
    if (dis->CtlID == kIdCheckVsync) {
      is_checked = vsync_checked_;
    } else if (dis->CtlID == kIdCheckPcss) {
      is_checked = pcss_checked_;
    } else {
      is_checked = volfog_checked_;
    }

    const Gdiplus::REAL box_sz = static_cast<Gdiplus::REAL>(Scale(16));
    const Gdiplus::REAL box_y =
        static_cast<Gdiplus::REAL>(rc.top) + (static_cast<Gdiplus::REAL>(h) - box_sz) * 0.5f;
    const Gdiplus::REAL box_x = static_cast<Gdiplus::REAL>(rc.left);

    Gdiplus::Color box_fill = ToGdipColor(kColorEditBg, 235);
    Gdiplus::Color box_border =
        is_hovered ? Gdiplus::Color(255, 0x62, 0x72, 0x89) : ToGdipColor(kColorSecondaryBorder, 220);
    if (is_disabled) {
      box_fill = ToGdipColor(kColorDisabledBg, 190);
      box_border = ToGdipColor(kColorDisabledBorder, 190);
    } else if (is_checked) {
      const COLORREF c =
          is_pressed ? kColorAccentPressed : (is_hovered ? kColorAccentHover : kColorAccent);
      box_fill = ToGdipColor(c, 255);
      box_border = box_fill;
    }

    FillAndStrokeRoundRect(g, box_x, box_y, box_sz, box_sz, static_cast<Gdiplus::REAL>(Scale(4)),
                           box_fill, box_border, 1.0f);

    if (is_checked) {
      const Gdiplus::Color chk_color =
          is_disabled ? ToGdipColor(kColorDisabledText, 255) : Gdiplus::Color(255, 16, 19, 24);
      Gdiplus::Pen chk_pen(chk_color, static_cast<Gdiplus::REAL>(std::max(1, Scale(2))));
      chk_pen.SetStartCap(Gdiplus::LineCapRound);
      chk_pen.SetEndCap(Gdiplus::LineCapRound);
      chk_pen.SetLineJoin(Gdiplus::LineJoinRound);
      Gdiplus::PointF pts[3] = {
          {box_x + static_cast<Gdiplus::REAL>(Scale(4)), box_y + static_cast<Gdiplus::REAL>(Scale(8))},
          {box_x + static_cast<Gdiplus::REAL>(Scale(7)), box_y + static_cast<Gdiplus::REAL>(Scale(11))},
          {box_x + static_cast<Gdiplus::REAL>(Scale(12)), box_y + static_cast<Gdiplus::REAL>(Scale(5))},
      };
      g.DrawLines(&chk_pen, pts, 3);
    }

    std::wstring label = GetControlText(dis->hwndItem);
    RECT text_rc{static_cast<LONG>(box_x + box_sz) + Scale(8), rc.top, rc.right, rc.bottom};
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, is_disabled ? kColorDisabledText : kColorText);
    HGDIOBJ old_font = SelectObject(hdc, font_body_);
    DrawTextW(hdc, label.c_str(), -1, &text_rc,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(hdc, old_font);
    return;
  }

  const bool is_play = (dis->CtlID == kIdBtnPlay);

  Gdiplus::Color fill = ToGdipColor(kColorSecondary, 215);
  Gdiplus::Color border = ToGdipColor(kColorSecondaryBorder, 200);
  COLORREF text_color = kColorText;

  if (is_disabled) {
    fill = ToGdipColor(kColorDisabledBg, 175);
    border = ToGdipColor(kColorDisabledBorder, 165);
    text_color = kColorDisabledText;
  } else if (is_play) {
    const COLORREF c =
        is_pressed ? kColorAccentPressed : (is_hovered ? kColorAccentHover : kColorAccent);
    fill = ToGdipColor(c, 245);
    border = Gdiplus::Color(255, GetRValue(c), GetGValue(c), GetBValue(c));
    text_color = RGB(0x10, 0x13, 0x18);
  } else {
    const COLORREF c =
        is_pressed ? kColorSecondaryPressed : (is_hovered ? kColorSecondaryHover : kColorSecondary);
    fill = ToGdipColor(c, is_hovered ? 235 : 210);
    border = is_hovered ? Gdiplus::Color(235, 0x5A, 0x6A, 0x80) : ToGdipColor(kColorSecondaryBorder, 200);
    text_color = kColorText;
  }

  FillAndStrokeRoundRect(g, static_cast<Gdiplus::REAL>(rc.left), static_cast<Gdiplus::REAL>(rc.top),
                         static_cast<Gdiplus::REAL>(w), static_cast<Gdiplus::REAL>(h),
                         static_cast<Gdiplus::REAL>(Scale(7)), fill, border, 1.0f);

  std::wstring label = GetControlText(dis->hwndItem);
  SetBkMode(hdc, TRANSPARENT);
  SetTextColor(hdc, text_color);
  HGDIOBJ old_font = SelectObject(hdc, is_play ? font_play_ : font_button_);
  DrawTextW(hdc, label.c_str(), -1, &rc,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  SelectObject(hdc, old_font);
}

HBRUSH LauncherWindow::OnCtlColor(HDC hdc, HWND ctrl, UINT msg) {
  (void)ctrl;
  SetBkMode(hdc, TRANSPARENT);
  if (msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX) {
    SetTextColor(hdc, kColorText);
    SetBkColor(hdc, kColorEditBg);
    return edit_brush_;
  }
  SetTextColor(hdc, kColorText);
  SetBkColor(hdc, kColorCardBg);
  return card_brush_;
}

void LauncherWindow::OnCommand(WORD control_id, WORD notify_code) {
  if (control_id == kIdEditGamePath && notify_code == EN_CHANGE && !updating_path_text_) {
    RefreshValidation();
    return;
  }
  if ((control_id == kIdComboResolution || control_id == kIdComboAa) &&
      notify_code == CBN_SELCHANGE) {
    UpdateFooterSummary();
    return;
  }
  if (notify_code != BN_CLICKED) {
    return;
  }

  switch (control_id) {
    case kIdBtnBrowseIso:
      OnBrowseIso();
      break;
    case kIdBtnBrowseFolder:
      OnBrowseFolder();
      break;
    case kIdBtnExtract:
      OnExtractOrCancel();
      break;
    case kIdCheckVsync:
      vsync_checked_ = !vsync_checked_;
      InvalidateRect(check_vsync_, nullptr, FALSE);
      break;
    case kIdCheckPcss:
      pcss_checked_ = !pcss_checked_;
      InvalidateRect(check_pcss_, nullptr, FALSE);
      break;
    case kIdCheckVolfog:
      volfog_checked_ = !volfog_checked_;
      InvalidateRect(check_volfog_, nullptr, FALSE);
      break;
    case kIdBtnSave:
      OnSaveConfig();
      break;
    case kIdBtnPlay:
      OnPlay();
      break;
    default:
      break;
  }
}

std::wstring LauncherWindow::PickFileIso() {
  IFileOpenDialog* dialog = nullptr;
  HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog));
  if (FAILED(hr) || !dialog) {
    return {};
  }

  DWORD options = 0;
  if (SUCCEEDED(dialog->GetOptions(&options))) {
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST);
  }
  dialog->SetTitle(L"Select Armored Core: For Answer ISO or XISO");

  const COMDLG_FILTERSPEC filters[] = {
      {L"Xbox 360 Disc Images (*.iso; *.xiso)", L"*.iso;*.xiso"},
      {L"All Files (*.*)", L"*.*"},
  };
  dialog->SetFileTypes(2, filters);
  dialog->SetFileTypeIndex(1);

  std::wstring result;
  if (SUCCEEDED(dialog->Show(hwnd_))) {
    IShellItem* item = nullptr;
    if (SUCCEEDED(dialog->GetResult(&item)) && item) {
      PWSTR path = nullptr;
      if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
        result = path;
        CoTaskMemFree(path);
      }
      item->Release();
    }
  }
  dialog->Release();
  return result;
}

std::wstring LauncherWindow::PickFolder(const std::filesystem::path& initial_dir,
                                        const wchar_t* title) {
  IFileOpenDialog* dialog = nullptr;
  HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog));
  if (FAILED(hr) || !dialog) {
    return {};
  }

  DWORD options = 0;
  if (SUCCEEDED(dialog->GetOptions(&options))) {
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
  }
  dialog->SetTitle(title);

  if (!initial_dir.empty()) {
    IShellItem* init_item = nullptr;
    const std::wstring init_w = initial_dir.wstring();
    if (SUCCEEDED(SHCreateItemFromParsingName(init_w.c_str(), nullptr, IID_PPV_ARGS(&init_item))) &&
        init_item) {
      dialog->SetFolder(init_item);
      init_item->Release();
    }
  }

  std::wstring result;
  if (SUCCEEDED(dialog->Show(hwnd_))) {
    IShellItem* item = nullptr;
    if (SUCCEEDED(dialog->GetResult(&item)) && item) {
      PWSTR path = nullptr;
      if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
        result = path;
        CoTaskMemFree(path);
      }
      item->Release();
    }
  }
  dialog->Release();
  return result;
}

void LauncherWindow::OnBrowseIso() {
  const std::wstring picked = PickFileIso();
  if (picked.empty()) {
    return;
  }
  const std::string normalized = PathToUtf8ForwardSlash(std::filesystem::path(picked));
  updating_path_text_ = true;
  SetWindowTextW(edit_game_path_, Utf8ToWide(normalized).c_str());
  updating_path_text_ = false;
  RefreshValidation();
}

void LauncherWindow::OnBrowseFolder() {
  const std::wstring current = GetControlText(edit_game_path_);
  std::filesystem::path init_dir;
  if (!current.empty()) {
    std::error_code ec;
    const std::filesystem::path p(current);
    if (std::filesystem::is_directory(p, ec)) {
      init_dir = p;
    } else if (std::filesystem::is_directory(p.parent_path(), ec)) {
      init_dir = p.parent_path();
    }
  }
  const std::wstring picked = PickFolder(init_dir, L"Select Extracted AC:FA Game Folder");
  if (picked.empty()) {
    return;
  }
  const std::string normalized = PathToUtf8ForwardSlash(std::filesystem::path(picked));
  updating_path_text_ = true;
  SetWindowTextW(edit_game_path_, Utf8ToWide(normalized).c_str());
  updating_path_text_ = false;
  RefreshValidation();
}

void LauncherWindow::OnExtractOrCancel() {
  if (is_extracting_) {
    extractor_.Cancel();
    SetStatusText(L"Cancelling Extraction...", L"Waiting for rexglue.exe to stop.",
                  kColorStatusWarn);
    return;
  }

  if (!validation_.valid || !validation_.IsDiscImage()) {
    MessageBoxW(hwnd_, L"Select a valid ISO or XISO disc image before extracting.",
                L"Cannot Extract", MB_OK | MB_ICONWARNING);
    return;
  }
  if (!rexglue_exe_exists_) {
    MessageBoxW(hwnd_, L"rexglue.exe was not found. Direct ISO mounting is still available.",
                L"Extractor Unavailable", MB_OK | MB_ICONERROR);
    return;
  }

  const std::filesystem::path default_dest = DefaultExtractDestination(paths_);
  std::filesystem::path init_dir = default_dest;
  std::error_code ec;
  if (!std::filesystem::exists(init_dir, ec)) {
    init_dir = default_dest.parent_path();
  }

  const std::wstring picked = PickFolder(init_dir, L"Choose Destination Folder for Extraction");
  if (picked.empty()) {
    return;
  }

  pending_extract_dest_ = std::filesystem::path(picked);
  const std::filesystem::path source_image = PathFromUtf8(WideToUtf8(GetControlText(edit_game_path_)));

  SetBusyState(true);
  SetStatusText(L"Extracting Disc Image...", L"Starting rexglue.exe...", kColorStatusWarn);

  HWND target_hwnd = hwnd_;
  const bool started = extractor_.Start(
      paths_.rexglue_exe, source_image, pending_extract_dest_,
      [target_hwnd](const std::string& line) {
        auto* copy = new std::string(line);
        if (!PostMessageW(target_hwnd, kMsgExtractProgress, 0, reinterpret_cast<LPARAM>(copy))) {
          delete copy;
        }
      },
      [target_hwnd](const ExtractResult& result) {
        auto* copy = new ExtractResult(result);
        if (!PostMessageW(target_hwnd, kMsgExtractComplete, 0, reinterpret_cast<LPARAM>(copy))) {
          delete copy;
        }
      });

  if (!started) {
    SetBusyState(false);
    RefreshValidation();
    MessageBoxW(hwnd_, L"Failed to start ISO extraction process.", L"Extraction Error",
                MB_OK | MB_ICONERROR);
  }
}

void LauncherWindow::OnExtractProgress(const std::string& line) {
  if (!line.empty()) {
    SetStatusText(L"Extracting Disc Image...", Utf8ToWide(line), kColorStatusWarn);
  }
}

void LauncherWindow::OnExtractComplete(const ExtractResult& result) {
  SetBusyState(false);
  if (result.ok) {
    const std::string dest_utf8 = PathToUtf8ForwardSlash(pending_extract_dest_);
    updating_path_text_ = true;
    SetWindowTextW(edit_game_path_, Utf8ToWide(dest_utf8).c_str());
    updating_path_text_ = false;
    RefreshValidation();
    MessageBoxW(hwnd_, L"Disc image extracted successfully. Game path updated.",
                L"Extraction Complete", MB_OK | MB_ICONINFORMATION);
  } else {
    RefreshValidation();
    const std::wstring msg = result.message.empty()
                                 ? (L"Extraction failed (exit code " +
                                    std::to_wstring(result.exit_code) + L").")
                                 : Utf8ToWide(result.message);
    MessageBoxW(hwnd_, msg.c_str(), L"Extraction Failed", MB_OK | MB_ICONERROR);
  }
}

bool LauncherWindow::SaveCurrentSettings(std::string* error_out) {
  settings_ = GatherSettingsFromControls();
  const ConfigIoResult res = SaveSettings(settings_, paths_.acfa_toml, paths_.f6_settings_ini);
  if (!res.ok) {
    if (error_out) {
      *error_out = res.error;
    }
    return false;
  }
  return true;
}

void LauncherWindow::OnSaveConfig() {
  std::string err;
  if (!SaveCurrentSettings(&err)) {
    const std::wstring msg =
        err.empty() ? L"Failed to save configuration files." : Utf8ToWide(err);
    MessageBoxW(hwnd_, msg.c_str(), L"Save Failed", MB_OK | MB_ICONERROR);
    return;
  }
  RefreshValidation();
  footer_config_text_ =
      L"Saved: " + Utf8ToWide(PathToUtf8ForwardSlash(paths_.f6_settings_ini));
  InvalidateRectLogical(kFooterPillX, kFooterPillY, kFooterPillW, kFooterPillH);
}

void LauncherWindow::OnPlay() {
  std::string err;
  if (!SaveCurrentSettings(&err)) {
    const std::wstring msg =
        err.empty() ? L"Failed to save configuration files." : Utf8ToWide(err);
    MessageBoxW(hwnd_, msg.c_str(), L"Save Failed", MB_OK | MB_ICONERROR);
    return;
  }

  RefreshValidation();
  if (!validation_.valid) {
    MessageBoxW(hwnd_, L"Please select a valid AC:FA ISO, XISO, or extracted game folder first.",
                L"Game Files Required", MB_OK | MB_ICONWARNING);
    return;
  }

  std::error_code ec;
  if (paths_.acfa_exe.empty() || !std::filesystem::is_regular_file(paths_.acfa_exe, ec)) {
    MessageBoxW(hwnd_, L"acfa.exe was not found. Please build the project first.",
                L"Executable Not Found", MB_OK | MB_ICONERROR);
    return;
  }

  const std::wstring exe_w = paths_.acfa_exe.wstring();
  const std::wstring cfg_w = paths_.acfa_toml.wstring();
  const std::wstring game_w = PathFromUtf8(settings_.game_root).wstring();
  const std::wstring work_dir = paths_.acfa_exe.parent_path().wstring();

  std::wstring cmd_line =
      L"\"" + exe_w + L"\" --config_file=\"" + cfg_w + L"\" --game_data_root=\"" + game_w + L"\"";
  std::vector<wchar_t> cmd_buf(cmd_line.begin(), cmd_line.end());
  cmd_buf.push_back(L'\0');

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};

  const BOOL launched = CreateProcessW(exe_w.c_str(), cmd_buf.data(), nullptr, nullptr, FALSE, 0,
                                       nullptr, work_dir.c_str(), &si, &pi);
  if (!launched) {
    const DWORD last_err = GetLastError();
    const std::wstring msg = L"Failed to launch acfa.exe.\n\n" + FormatWin32Error(last_err);
    MessageBoxW(hwnd_, msg.c_str(), L"Launch Failed", MB_OK | MB_ICONERROR);
    return;
  }

  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  PostQuitMessage(0);
}

}  // namespace acfa_launcher
