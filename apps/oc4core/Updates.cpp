#include "Updates.h"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <mutex>
#include <thread>

#ifdef OC4_HAVE_VELOPACK
#include "Velopack.hpp"
#include <memory>
#endif

namespace oc4::host
{
	void startUpdates()
	{
#ifdef OC4_HAVE_VELOPACK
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

	int updateNow()
	{
#ifdef OC4_HAVE_VELOPACK
		try
		{
			Velopack::UpdateManager manager(std::make_unique<Velopack::GithubSource>(OC4_UPDATE_REPO, "", true));
			std::printf("this is %s; looking for a newer release at %s\n", manager.GetCurrentVersion().c_str(), OC4_UPDATE_REPO);
			const auto update = manager.CheckForUpdates();
			if (!update)
			{
				std::printf("no newer release\n");
				return 0;
			}
			std::printf("downloading %s\n", update->TargetFullRelease.Version.c_str());
			manager.DownloadUpdates(*update);
			std::printf("installing it; the program starts again\n");
			manager.WaitExitThenApplyUpdates(*update, false, true, { "--menu" });
			return 0;
		}
		catch (const std::exception& e)
		{
			// (also when this copy was not installed from a release: a build from source)
			std::printf("cannot update: %s\n", e.what());
			return 1;
		}
#else
		std::printf("this build cannot update itself (built without OC4_VELOPACK_DIR)\n");
		return 1;
#endif
	}

	namespace
	{
		std::mutex g_updateMutex;
		std::string g_updateVersion; // (the newer release found; guarded by g_updateMutex)
		std::once_flag g_updateAsked;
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
#ifdef OC4_HAVE_VELOPACK
		std::call_once(g_updateAsked, [] {
			std::thread([] {
				try
				{
					Velopack::UpdateManager manager(std::make_unique<Velopack::GithubSource>(OC4_UPDATE_REPO, "", true));
					if (const auto update = manager.CheckForUpdates())
					{
						std::lock_guard lock(g_updateMutex);
						g_updateVersion = update->TargetFullRelease.Version;
						std::printf("[oc4core] updates: %s is available (the menu offers it)\n", g_updateVersion.c_str());
					}
				}
				catch (const std::exception&)
				{
					// (not an installed release, or no network: no notice)
				}
			}).detach();
		});
#endif
	}

	std::string updateAvailable()
	{
		std::lock_guard lock(g_updateMutex);
		return g_updateVersion;
	}

	const std::string& installedVersion()
	{
		static const std::string version = []() -> std::string {
#ifdef OC4_HAVE_VELOPACK
			try
			{
				Velopack::UpdateManager manager(std::make_unique<Velopack::GithubSource>(OC4_UPDATE_REPO, "", true));
				// (its string may carry the C string's closing zero)
				return manager.GetCurrentVersion().c_str();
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
