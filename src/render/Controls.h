#pragma once

// The theme's pull down and edit box, as the screens (UiLayer) and the popups (PopupPanel) draw
// them: their skins by name from Civ4Theme_ComboBox.thm and Civ4Theme_Edit.thm, their measures
// from there and from Wine (BtS 3.19 at 1600 x 900: BUG's options and scripts' popups).

#include "render/Overlay.h"
#include "render/Theme.h"

#include <array>
#include <string>

namespace oc4::render
{
	struct ComboLook
	{
		// A row of its open list: the text's 22 and TextMargin's 2 above and below; the list's
		// border round them 6 (PopupBoxTableBorder's Size_Margin); a row's text 12 in (PopupItem_
		// ContentMargin's 2 and TextMargin's 10).
		static constexpr float kRow = 26, kBorder = 6, kText = 12, kButton = 25;

		std::array<Theme::Skin, 3> view, button; // plain, under the mouse, its list open
		Theme::Skin focus, inner, border, select;
		Color text{ 64 / 255.0f, 40 / 255.0f, 38 / 255.0f }, shadow{ 1, 227 / 255.0f, 200 / 255.0f }, chosen{ 1, 0.83f, 0.49f };

		void read(Theme& t)
		{
			constexpr std::string_view combo = "GFC_Control_StandardComboBox_Style", popup = "SF_CtrlTheme_Civ4_Control_ComboBox_Standard_PopupButton_Style";
			const std::string v = "GFC_CtrlTheme_Bitmap_Control_ComboBox_Skin_ViewItem_", b = "GFC_CtrlTheme_Bitmap_Control_Button_Skin_";
			view = { t.skin(combo, v + "Default"), t.skin(combo, v + "Rollover"), t.skin(combo, v + "Popupselect") };
			button = { t.skin(popup, b + "Default"), t.skin(popup, b + "Rollover"), t.skin(popup, b + "Press") };
			focus = t.skin("SF_CtrlTheme_Civ4_Control_ComboBox_Standard_Border_Style", "GFC_CtrlTheme_Bitmap_Control_Border_Skin_Full_Default");
			inner = t.skin("SF_CtrlTheme_Civ4_Control_ComboBox_Standard_PopupBoxTable_Style", "GFC_CtrlTheme_Bitmap_Control_Table_Skin_Inner_Default");
			border = t.skin("SF_CtrlTheme_Civ4_Control_ComboBox_Standard_PopupBoxTableBorder_Style", "GFC_CtrlTheme_Bitmap_Control_Border_Skin_Full_Default");
			// (its sides' fill left out: the list's inner skin is drawn under the whole border here)
			std::erase_if(border, [](const Theme::Layer& l) { return l.sidesFill && !l.image; });
			select = t.skin(combo, "GFC_CtrlTheme_Bitmap_Control_ComboBox_Skin_PopupItem_Select");
			text = t.colour("SF_CtrlTheme_Civ4_Control_Color_AltText", text);
			shadow = t.colour("SF_CtrlTheme_Civ4_Control_Color_AltTextShadow", shadow);
			chosen = t.colour("SF_CtrlTheme_Civ4_Control_Color_SelectText", chosen);
		}
		bool empty() const { return view[0].empty(); }

		// The box, and its button at the right; with its list open both pressed in, the focus's ring
		// round them.
		void box(Overlay& o, float x0, float y0, float x1, float y1, bool hot, bool open, float alpha = 1) const
		{
			const size_t st = open ? 2 : hot ? 1 : 0;
			const float bx = x1 - std::min(kButton, (x1 - x0) / 3);
			Theme::draw(o, view[view[st].empty() ? 0 : st], x0, y0, bx, y1, alpha);
			Theme::draw(o, button[button[st].empty() ? 0 : st], bx, y0, x1, y1, alpha);
			if (open)
				Theme::draw(o, focus, x0, y0, x1, y1, alpha);
		}
		void list(Overlay& o, float x0, float y0, float x1, float y1) const
		{
			Theme::draw(o, inner, x0, y0, x1, y1);
			Theme::draw(o, border, x0, y0, x1, y1);
		}
	};

	// Its place here is its ring's: 3 in from the control's own edge on every side (the skin's Indent).
	struct EditLook
	{
		Theme::Skin inner;
		std::array<Theme::Skin, 4> border; // not typed into, typed into (the focus's blue ring), greyed, greyed and typed into

		void read(Theme& t)
		{
			const std::string_view style = "SF_CtrlTheme_Civ4_Control_Edit_Standard_Border_Style";
			const std::string full = "GFC_CtrlTheme_Bitmap_Control_Border_Skin_Full_";
			inner = t.skin("GFC_Control_StandardEdit_Style", "GFC_CtrlTheme_Bitmap_Control_Edit_Skin_Inner_Default");
			border = { t.skin(style, full + "Inactive"), t.skin(style, full + "Default"), t.skin(style, full + "InactiveDisable"), t.skin(style, full + "Disable") };
		}
		bool empty() const { return border[0].empty(); }

		void box(Overlay& o, float x0, float y0, float x1, float y1, bool enabled, bool focus, float alpha = 1) const
		{
			// (a quarter black, inside the border's Size_Margin, 6, 2, 6 and 3)
			if (enabled)
				Theme::draw(o, inner, x0 + 3, y0 - 1, x1 - 3, y1, alpha);
			Theme::draw(o, border[(enabled ? 0 : 2) + (focus ? 1 : 0)], x0 - 3, y0 - 3, x1 + 3, y1 + 3, alpha);
		}
	};
}
