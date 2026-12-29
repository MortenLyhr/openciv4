// Checks the autosaves' rules (apps/oc4core/AutoSaves.h), as the running original showed them with
// CivilizationIV.ini's AutoSaveInterval and MaxAutoSaves: when, the file names, and which old
// ones go; and openciv4's own names.

#include "AutoSaves.h"

#include <cstdio>
#include <fstream>
#include <future>
#include <vector>

using namespace oc4::host;
namespace fs = std::filesystem;

namespace
{
	int failures = 0;

	void check(bool ok, const char* what)
	{
		if (!ok)
		{
			std::printf("FAILED: %s\n", what);
			++failures;
		}
	}
}

int main()
{
	// When: the game's first turn, then every interval's; none with 0.
	const AutoSaveSettings ini; // (4, 5)
	check(autoSaveDue(ini, 0, true), "the game's first turn");
	check(!autoSaveDue(ini, 1, false) && !autoSaveDue(ini, 3, false) && autoSaveDue(ini, 4, false) && autoSaveDue(ini, 8, false), "every 4th turn");
	check(autoSaveDue({ 1, 10 }, 7, false), "every turn");
	check(!autoSaveDue({ 0, 5 }, 0, true) && !autoSaveDue({ 0, 5 }, 4, false), "interval 0: none, the first neither");

	// The names: the year as the original writes it.
	check(autoSaveName(true, -4000) == L"AutoSave_Initial_BC-4000.CivBeyondSwordSave", "the initial save's name");
	check(autoSaveName(false, -3840) == L"AutoSave_BC-3840.CivBeyondSwordSave", "a BC year");
	check(autoSaveName(false, 1250) == L"AutoSave_AD-1250.CivBeyondSwordSave", "an AD year (not seen: written as a BC one)");

	// openciv4's own: the kept ones in turn (every turn, 10 kept).
	check(openciv4AutoSaveName(L"AutoSave_Rome_1", { 1, 10, true }, 23) == L"AutoSave_Rome_1_3.CivBeyondSwordSave", "openciv4's, slot 3");
	check(openciv4AutoSaveName(L"AutoSave_Rome_1", { 4, 5, true }, 24) == L"AutoSave_Rome_1_1.CivBeyondSwordSave", "openciv4's, every 4th, 5 kept");

	// openciv4's own kept for good: one save in each 25 turns, whatever the interval.
	check(openciv4KeepsForGood({ 1, 10, true }, 25) && !openciv4KeepsForGood({ 1, 10, true }, 24) && !openciv4KeepsForGood({ 1, 10, true }, 26),
		"every turn: turn 25 kept");
	check(openciv4KeepsForGood({ 5, 5, true }, 50) && !openciv4KeepsForGood({ 5, 5, true }, 45) && !openciv4KeepsForGood({ 5, 5, true }, 55),
		"every 5th: turn 50 kept");
	check(openciv4KeepsForGood({ 4, 5, true }, 28) && !openciv4KeepsForGood({ 4, 5, true }, 24) && !openciv4KeepsForGood({ 4, 5, true }, 32)
			&& openciv4KeepsForGood({ 4, 5, true }, 52) && openciv4KeepsForGood({ 4, 5, true }, 100),
		"every 4th: 28, 52, 76, 100 kept (the first after each 25th)");
	check(!openciv4KeepsForGood({ 4, 5, true }, 0), "not the game's first turn");

	// The oldest AutoSave_<year> beyond the kept go; the initial save and other files stay (as seen:
	// with 3 kept, the 4th AutoSave_<year> takes the oldest, AutoSave_Initial_ stays).
	const fs::path folder = fs::temp_directory_path() / "oc4_auto_saves_test";
	fs::remove_all(folder);
	fs::create_directories(folder);
	const auto now = fs::file_time_type::clock::now();
	const wchar_t* names[] = { L"AutoSave_Initial_BC-4000.CivBeyondSwordSave", L"AutoSave_BC-3840.CivBeyondSwordSave",
		L"AutoSave_BC-3680.CivBeyondSwordSave", L"AutoSave_BC-3520.CivBeyondSwordSave" };
	for (int i = 0; i < 4; ++i)
	{
		std::ofstream(folder / names[i]) << i;
		fs::last_write_time(folder / names[i], now - std::chrono::hours(4 - i));
	}
	std::ofstream(folder / L"Mine.CivBeyondSwordSave") << 9;
	fs::last_write_time(folder / L"Mine.CivBeyondSwordSave", now - std::chrono::hours(9));
	// All of them the original's (nothing on openciv4's list): none goes, however few are kept.
	const fs::path list = folder / "openciv4" / "autosaves.txt";
	check(OwnAutoSaves(list, folder).beyond(1).empty(), "the original's autosaves: never openciv4's to delete");
	// A name the original's save has: another for openciv4's.
	check(OwnAutoSaves(list, folder).freeName(names[3]) == L"AutoSave_BC-3520_openciv4.CivBeyondSwordSave", "a name taken by the original's");
	check(OwnAutoSaves(list, folder).freeName(L"AutoSave_BC-3360.CivBeyondSwordSave") == L"AutoSave_BC-3360.CivBeyondSwordSave", "a free name as it is");
	// openciv4's own, each read back from the list: its initial save and three more.
	const wchar_t* ours[] = { L"AutoSave_Initial_BC-4000_openciv4.CivBeyondSwordSave", L"AutoSave_BC-3360.CivBeyondSwordSave",
		L"AutoSave_BC-3200.CivBeyondSwordSave", L"AutoSave_BC-3040.CivBeyondSwordSave" };
	for (int i = 0; i < 4; ++i)
	{
		std::ofstream(folder / ours[i]) << "ours " << i;
		fs::last_write_time(folder / ours[i], now - std::chrono::minutes(40 - i));
		OwnAutoSaves(list, folder).add(ours[i]);
	}
	const OwnAutoSaves own(list, folder);
	check(own.holds(ours[0]) && own.holds(ours[3]) && !own.holds(names[1]) && !own.holds(L"Mine.CivBeyondSwordSave"), "which are openciv4's");
	check(own.freeName(ours[3]) == ours[3], "its own it writes over");
	const std::vector<fs::path> beyond = own.beyond(2);
	check(beyond.size() == 1 && beyond[0].filename() == ours[1], "openciv4's oldest AutoSave_<year> beyond the two kept");
	check(own.beyond(3).empty(), "three kept: none to go, the initial save not counted");
	check(own.beyond(1).size() == 2, "one kept: openciv4's two older go, nothing else");
	// The original writes over one of them: no longer openciv4's.
	std::ofstream(folder / ours[1]) << "the original's now";
	check(!OwnAutoSaves(list, folder).holds(ours[1]) && OwnAutoSaves(list, folder).beyond(1).size() == 1, "one the original wrote over stays");
	// A damaged list, or one naming a file elsewhere: nothing to delete.
	std::ofstream(list) << "x\n\n1 2\n5 5 ../Mine.CivBeyondSwordSave\n";
	check(OwnAutoSaves(list, folder).beyond(1).empty(), "a damaged list deletes nothing");
	// The shared games' saves: the last of each game kept, another game's and the player's own let be.
	fs::remove_all(folder);
	fs::create_directories(folder);
	const std::wstring stem = L"AutoSave_Rome_1234ABCD";
	for (int turn = 0; turn < 12; ++turn)
	{
		const fs::path file = folder / sharedSaveName(stem, turn);
		std::ofstream(file) << turn;
		fs::last_write_time(file, now - std::chrono::minutes(12 - turn));
	}
	for (const wchar_t* other : { L"AutoSave_Rome_1234ABCE_T0001.CivBeyondSwordSave", L"AutoSave_Greece_1234ABCD_T0001.CivBeyondSwordSave", L"Mine.CivBeyondSwordSave" })
	{
		std::ofstream(folder / other) << 1;
		fs::last_write_time(folder / other, now - std::chrono::hours(9));
	}
	const std::vector<fs::path> gone = sharedSavesBeyond(folder, stem, 10);
	check(gone.size() == 2 && gone[0].filename() == sharedSaveName(stem, 1) && gone[1].filename() == sharedSaveName(stem, 0), "the two oldest of this shared game go, nothing else");
	fs::remove_all(folder);

	// A script's own file name (CyGame.saveGame).
	check(scriptSavePath("/a/Saves/single/Jul_x.CivBeyondSwordSave") == fs::path("/a/Saves/single/Jul_x.CivBeyondSwordSave"), "a plain name stays");
	check(scriptSavePath("/a/\xD0\x9A\xD0\xB8\xD1\x97\xD0\xB2") == fs::path(u8"/a/\u041A\u0438\u0457\u0432"), "a name in UTF-8 is that name");
#ifndef _WIN32
	check(scriptSavePath("/J\xC3\xB6rg/Jo\xE3o") == fs::path("/J\xC3\xB6rg/Jo\xC3\xA3o"), "a Latin-1 name in a UTF-8 folder becomes UTF-8, the folder stays");
	check(scriptSavePath("/a/b\xC3") == fs::path("/a/b\xC3\x83"), "a cut off letter is Latin-1");
#endif

	// Writes nobody waits for: one at a time, in order, the newest of those that wait wins, the last one is always run.
	{
		std::mutex m;
		std::vector<int> ran;
		int together = 0, most = 0;
		std::promise<void> go;
		std::shared_future<void> gate = go.get_future().share();
		{
			NewestWrite writes;
			const auto job = [&](int n, bool held) {
				return [&, n, held] {
					{ std::lock_guard l(m); most = std::max(most, ++together); }
					if (held)
						gate.wait();
					std::lock_guard l(m);
					ran.push_back(n);
					--together;
				};
			};
			check(!writes.put(job(1, true)), "the first write starts");
			check(!writes.put(job(2, false)), "a second waits for it");
			check(writes.put(job(3, false)), "a third takes the waiting one's place");
			check(writes.put(job(4, false)), "and a fourth the third's");
			{ std::lock_guard l(m); check(ran.empty(), "handing in does not wait for a write"); }
			go.set_value();
		} // (the destructor finishes what runs and what waits)
		check(ran == std::vector<int>{ 1, 4 }, "the running one and the newest are written, in that order");
		check(most == 1, "never two writes at once");
		NewestWrite again;
		for (int i = 0; i < 200; ++i)
			again.put([&] { std::lock_guard l(m); ran.push_back(100); });
	}

	if (failures)
	{
		std::printf("auto_saves_test: %d failed\n", failures);
		return 1;
	}
	std::printf("auto_saves_test: all passed\n");
	return 0;
}
