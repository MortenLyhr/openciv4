#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <thread>

namespace oc4::audio
{
	// The browser's output, 48 kHz stereo: a thread mixes into a ring that an audio worklet plays, so the sound goes on while the main thread is busy.
	class WebOutput
	{
	public:
		using Render = std::function<void(float* out, int frames)>;

		explicit WebOutput(Render render);
		~WebOutput();

		bool ok() const { return m_thread.joinable(); }
		void setVolume(float volume) { m_volume = volume; }

	private:
		static constexpr uint32_t kBlock = 1024, kFrames = 4 * kBlock;

		void run();

		Render m_render;
		std::atomic<float> m_volume = 1;
		std::atomic<bool> m_stop = false;
		std::atomic<uint32_t> m_state[3]{}; // frames written, frames read, the worklet has started
		std::array<float, kFrames * 2> m_ring{};
		std::thread m_thread;
	};
}
