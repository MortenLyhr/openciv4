#pragma once

// The game's interface theme as the original engine reads it: Resource/Civ4.thm and
// the files it includes (Scaleform GFC theme scripts). They define styles by name
// ("Panel_Game_HudStat_Style", "Button_HUDAdvisorDomestic_Style", ...) whose properties are
// named by their scopes (with GFC_Control_Panel { .Flag_NoInnerFill } is
// GFC_Control_Panel_Flag_NoInnerFill), inherit through `map`, and draw with skins: layers of
// a cell of a TGA picture cut into nine by a margin, placed by an indent, stretched, kept at
// its size or left empty in the middle, tinted by a colour. The fonts are there too (Sylfaen
// at four sizes).
//
// What the screens need from it: a panel's inner skin and its border's, a button's
// background skin and image in each state, the fonts. Pictures come from the layers'
// Resource folders (a mod's first).

#include "render/MapSnapshot.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace oc4::render
{
	class Overlay;

	class Theme
	{
	public:
		// A TGA picture, premultiplied BGRA (tinted copies are pictures of their own).
		struct Picture
		{
			uint64_t key = 0; // for Overlay::image
			std::vector<uint8_t> bgra;
			uint32_t width = 0, height = 0;
			std::string path; // as the theme names it
		};
		// A part of a picture.
		struct Bitmap
		{
			const Picture* picture = nullptr;
			float x0 = 0, y0 = 0, x1 = 0, y1 = 0; // in its pixels
			explicit operator bool() const { return picture != nullptr; }
			float width() const { return x1 - x0; }
			float height() const { return y1 - y0; }
		};
		struct Layer
		{
			enum class Middle : uint8_t
			{
				Stretch, Fixed, Empty, Fill, Tile // (Tile: at its size, repeated)
			};
			Bitmap image;          // cut into nine by the margin
			Bitmap center;         // drawn at its size in the middle (a checkbox's mark)
			float margin[4]{};     // left, top, right, bottom: the image's corners and sides
			float indent[4]{};     // the layer's place inside the control: left, top, right, bottom
			Middle middle = Middle::Stretch;
			bool sides = true;     // the edges are drawn
			bool section[4]{ true, true, true, true }; // its left, top, right, bottom columns / rows drawn
			Color fill{};          // Middle::Fill, or the sides with sidesFill
			float fillAlpha = 0;
			// Tinted by the panel's own inner colour (FactorColor GFC_Control_Panel_Color_Inner),
			// which a script's setPanelColor changes (the tech advisor's known, researched and
			// open techs); its alpha the theme's.
			bool panelColour = false;
			float tintAlpha = 1;
			bool atHeight = false;  // its left and right at their own height, in the middle (GFC_BITMAPSKIN_SECTION_VFIXED_CENTER)
			bool backcaps = false;  // its fill only behind the next layer's caps, the ring inside that one's margin (GFC_BITMAPSKIN_BACKCAPS_REGION)
			bool softcaps = false;  // its picture's soft edge over what is behind (GFC_BITMAPSKIN_BACKCAPS_PARTIAL)
			bool sidesFill = false; // the ring inside its margin filled with its FactorColor (GFC_BITMAPSKIN_SIDES_FILL: a window's border round its glass)
		};
		using Skin = std::vector<Layer>;
		struct Panel
		{
			Skin inner, border;
			float inset[4]{}; // its inner's place inside its border (that one's Size_Margin)
			// How much lower than its place it is drawn when it has no title: the empty title is as
			// high as its inset, and its box starts under it, at its middle or at its top
			// (Flag_Title_Pos and Size_TitleInsetMargin_*, Civ4Theme_Border.thm).
			float emptyTitle = 0;
			float margin[4]{};       // what is attached to it starts this far in (its border's Size_Margin)
			bool stoneTitle = false; // its title is the dark bold one on stone (the Civilopedia's BLUE50 panels)
		};
		enum class State : uint8_t
		{
			Default, Rollover, Press, Disable, Toggle, ToggleRollover, TogglePress, ToggleDisable, Count
		};
		struct Button
		{
			std::array<Skin, size_t(State::Count)> skin;    // its background
			std::array<Bitmap, size_t(State::Count)> image; // its picture (an image button's)
			std::array<Skin, size_t(State::Count)> mark;    // a check box's or radio button's mark, over it
			// Its label's colour and shadow in each state (a stone button's are dark on light).
			bool coloured = false;
			std::array<Color, size_t(State::Count)> text{}, shadow{};
			std::array<float, size_t(State::Count)> textAlpha{}, shadowAlpha{};
			bool empty() const;
		};
		struct Font
		{
			std::wstring family = L"Sylfaen";
			float size = 14;
			bool bold = false, italic = false;
		};

		Theme();
		~Theme();

		// roots: the layers' Assets folders, highest first (Resource/Civ4.thm beside one, or in it).
		// common: a file read in the place of Beyond the Sword's own Civ4Theme_Common.thm, the fonts and
		// colours (an art pack's; a mod's own theme keeps its own). Loading again takes the looks given out
		// before with it (panel, button, table); the pictures in a Skin stay.
		bool load(const std::vector<std::filesystem::path>& roots, const std::filesystem::path& common = {});
		bool loaded() const;
		bool commonRead() const; // (load's common was read)
		// The folder whose Resource it came from.
		std::filesystem::path file() const;
		// The folders the game keeps its fonts in (it ships Sylfaen, which macOS lacks): each
		// layer's Resource/Civ4 and Resource/Fonts and Assets/res/Fonts, then the Windows/Fonts of
		// the Wine prefix the game is installed in, if it is. (Known once load has been called.)
		std::vector<std::filesystem::path> fontFolders() const;
		// Problems met while reading (unknown syntax, missing pictures), once each.
		const std::vector<std::string>& problems() const;

		// A style as the scripts name it ("Panel_City_Left_Style"), or by the name of the
		// PanelStyles / ButtonStyles value they pass (PANEL_STYLE_EMPTY); nullptr when the theme
		// has none.
		const Panel* panel(std::string_view style);
		const Button* button(std::string_view style);
		// Any skin of a style by its property ("GFC_CtrlTheme_Bitmap_Control_Window_Skin_Inner_Default"),
		// or a skin of the theme's own by its name (style empty); empty if there is none.
		Skin skin(std::string_view style, std::string_view property);
		// A progress bar's look (the stacked bars' too): its track, and the fill a bar's colour
		// tints (style: a progress style; the standard one when the theme has none such).
		struct Progress
		{
			Skin outer, track; // (HTrack, HInner)
			Layer fill;        // (HFillLeft's)
			Skin shade;        // a stacked bar's: black, a quarter, over all its parts (the theme's own HInner's second layer)
			Skin rim;          // over it all (HBorder)
		};
		const Progress* progress(std::string_view style);
		// A table's or list box's look (GFC_Control_Table): its rows' skins, every other row the
		// Alt_ one, under the mouse and selected; how high a row is at least, and the room
		// round a cell's content (style: a table style; the standard table when the theme has
		// none such).
		struct Table
		{
			enum Row : uint8_t
			{
				Default, Rollover, Select, SelectRollover, Multiselect, MultiselectRollover, RowCount
			};
			std::array<std::array<Skin, RowCount>, 2> row; // [alt][state]
			std::array<std::array<Skin, RowCount>, 2> unfocused; // (the same without the keyboard's focus: the screens')
			Skin inner; // its background (none with Flag_NoInnerFill: the Empty styles)
			// Its headers: the header table's (StyleId_HHeader) button (StyleId_HButton): the
			// standard one's bg_header.tga and header_h.tga, a light band with dark text; and
			// how high they are (Size_Header, 22).
			const Button* header = nullptr;
			// The column it is sorted by: its arrow (HSortAscendButton / HSortDescendButton's
			// image, table_sort_arrows.tga), up and down.
			Bitmap sortArrow[2];
			float headerHeight = 22;
			float cellHeight = 24;
			float content[4]{ 4, 2, 4, 2 }; // left, top, right, bottom
			float text[4]{ 4, 0, 4, 0 };    // the room round a cell's text in its content (Size_CellTextMargin)
			float headerRoom[4]{ 6, 3, 2, 1 }; // round a header's (its button's Size_BorderMargin and Size_ExtraMargin)
			// The line round it and the room it takes (StyleId_OuterBorder; none with Flag_NoBorder),
			// and what is over its rows' edges (StyleId_InnerBorder: the shade under its headers).
			Skin outerBorder, innerBorder;
			float border[4]{};
		};
		const Table* table(std::string_view style);

		// A colour of the theme's by its full name ("SF_CtrlTheme_Civ4_Control_Color_EndTurnDot_Red");
		// the fallback when it has none.
		Color colour(std::string_view name, Color fallback);
		// The bitmap with the colour added, less half (the AddSigned combine): how the end of turn
		// button's glass takes its red or green.
		Bitmap addSigned(const Bitmap& bitmap, Color colour);
		// The bitmap multiplied by the colour (the Modulate combine): a bar's fill in its colour.
		Bitmap modulate(const Bitmap& bitmap, Color colour, float alpha = 1);
		// The skin with its panel colour layers tinted by another colour (setPanelColor).
		Skin recoloured(const Skin& skin, Color colour);
		// The bitmap's brightness as the alpha of the colour (a glow drawn in black and white,
		// laid over what is under it in a colour: the multi list's pulse).
		Bitmap glow(const Bitmap& bitmap, Color colour);
		// A picture of the theme's folder no style names ("Civ4/arrow_ani_l_01.tga"), whole; empty without it.
		Bitmap picture(const std::string& path);
		// Font size 1..4 (the markup's <font=n>); the theme's, else the nearest it has.
		Font font(int size, bool bold = false, bool italic = false) const;

		// Draws a skin over the rectangle (each layer at its indent).
		static void draw(Overlay& overlay, const Skin& skin, float x0, float y0, float x1, float y1, float alpha = 1);
		// Whether the skin drawn over the rectangle draws anything at (x, y): not in a frame's
		// empty middle (GFC_BITMAPSKIN_CENTER_EMPTY), as the city screen's around the map.
		static bool covers(const Skin& skin, float x0, float y0, float x1, float y1, float x, float y);
		// A bitmap stretched over the rectangle.
		static void draw(Overlay& overlay, const Bitmap& bitmap, float x0, float y0, float x1, float y1, float alpha = 1);

		struct Impl;

	private:
		std::unique_ptr<Impl> m;
	};
}
