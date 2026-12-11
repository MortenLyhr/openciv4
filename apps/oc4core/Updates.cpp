#include "Updates.h"

#include <cstdio>
#include <exception>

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
}
