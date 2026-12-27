#include "Updates.h"

#include "Starter.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <mutex>
#include <string_view>
#include <thread>

#ifdef __EMSCRIPTEN__
#include <emscripten/em_js.h>
EM_JS_DEPS(oc4_newer_words, "free,$stringToNewUTF8");
// The version on the site, when the page is an older one and its own notice was put aside (tools/wasm/notice.js).
EM_JS(char*, oc4_newer, (), { const now = parent.oc4Page?.notice?.line(); return now ? stringToNewUTF8(now) : 0; });
#endif

#ifdef OC4_HAVE_VELOPACK
#include "Velopack.hpp"
#include <memory>
#endif

namespace oc4::host
{
	namespace
	{
		std::mutex g_updateMutex;
		std::string g_updateVersion; // (the newer release found; guarded by g_updateMutex)
		std::once_flag g_updateAsked;

#ifdef OC4_HAVE_VELOPACK
		// (a folder in place of an address, for trying an update: set when it is built, never later)
		std::unique_ptr<Velopack::UpdateManager> updateManager()
		{
			if constexpr (std::string_view(OC4_UPDATE_REPO).starts_with("https://"))
				return std::make_unique<Velopack::UpdateManager>(std::make_unique<Velopack::GithubSource>(OC4_UPDATE_REPO, "", true));
			else
				return std::make_unique<Velopack::UpdateManager>(std::make_unique<Velopack::FileSource>(OC4_UPDATE_REPO));
		}
#endif
	}

	void answerInstaller(int argc, wchar_t** argv)
	{
#ifdef OC4_HAVE_VELOPACK
		if (argc < 2 || !std::wstring_view(argv[1]).starts_with(L"--veloapp-"))
			return;
		try
		{
			Velopack::VelopackApp::Build().Run();
		}
		catch (const std::exception& e)
		{
			std::fprintf(stderr, "[oc4core] updates: %s\n", e.what());
		}
#endif
	}

	int updateNow(int waitFor)
	{
#ifdef OC4_HAVE_VELOPACK
		try
		{
			const auto manager = updateManager();
			std::printf("this is %s; looking for a newer release at %s\n", manager->GetCurrentVersion().c_str(), OC4_UPDATE_REPO);
			const auto update = manager->CheckForUpdates();
			if (!update)
			{
				std::printf("no newer release\n");
				return waitFor > 0 ? 1 : 0;
			}
			std::printf("downloading %s\n", update->TargetFullRelease.Version.c_str());
			manager->DownloadUpdates(*update);
			std::printf("installing it; the program starts again\n");
			if (waitFor > 0)
				manager->UnsafeApplyUpdates(update->TargetFullRelease, false, uint32_t(waitFor), true, { "--menu" });
			else
				manager->WaitExitThenApplyUpdates(*update, false, true, { "--menu" });
			return 0;
		}
		catch (const std::exception& e)
		{
			// (also when this copy was not installed from a release: a build from source)
			std::printf("cannot update: %s\n", e.what());
			return 1;
		}
#else
		(void)waitFor;
		std::printf("this build cannot update itself (built without OC4_VELOPACK_DIR)\n");
		return 1;
#endif
	}

	int updateCheck()
	{
#ifdef OC4_HAVE_VELOPACK
		try
		{
			if (const auto update = updateManager()->CheckForUpdates())
				std::printf("newer\t%s\n", update->TargetFullRelease.Version.c_str());
			return 0;
		}
		catch (const std::exception& e)
		{
			// (not an installed release, or no network)
			std::fprintf(stderr, "[oc4core] updates: %s\n", e.what());
		}
#endif
		return 1;
	}

	void checkForUpdateLater()
	{
		// (to see the notice without a newer release: OC4_TEST_UPDATE_NOTICE=<a version>; nothing is installed)
		if (const char* test = std::getenv("OC4_TEST_UPDATE_NOTICE"); test && *test)
		{
			std::lock_guard lock(g_updateMutex);
			g_updateVersion = test;
			return;
		}
		if (Starter* starter = Starter::get(); starter && !installedVersion().empty())
			std::call_once(g_updateAsked, [starter] {
				std::thread([starter] {
					// (it answers at once: "wait" while it is still looking)
					for (int i = 0; i < 60; ++i)
					{
						const std::string answer = starter->ask({ "update" });
						if (answer.starts_with("newer "))
						{
							std::lock_guard lock(g_updateMutex);
							g_updateVersion = answer.substr(6);
						}
						if (answer != "wait")
							return;
						std::this_thread::sleep_for(std::chrono::seconds(2));
					}
				}).detach();
			});
	}

	std::string updateAvailable()
	{
#ifdef __EMSCRIPTEN__
		if (char* newer = oc4_newer())
		{
			const std::string version = newer;
			std::free(newer);
			return version;
		}
#endif
		std::lock_guard lock(g_updateMutex);
		return g_updateVersion;
	}

	const std::string& installedVersion()
	{
		static const std::string version = []() -> std::string {
#ifdef __EMSCRIPTEN__
			const bool told = true; // (by the page, tools/wasm/mods.js)
#else
			const bool told = Starter::get() != nullptr;
#endif
			if (told)
			{
				const char* given = std::getenv("OC4_RELEASE");
				return given ? given : "";
			}
#ifdef OC4_HAVE_VELOPACK
			try
			{
				// (its string may carry the C string's closing zero)
				return updateManager()->GetCurrentVersion().c_str();
			}
			catch (const std::exception&)
			{
				// (a build from source, not a release's copy)
			}
#endif
			return {};
		}();
		return version;
	}
}
