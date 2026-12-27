#include "audio/WebOutput.h"

#include <emscripten/em_js.h>
#include <emscripten/threading.h>

EM_JS_DEPS(oc4_web_output, "$autoResumeAudioContext");

// clang-format off
// (the audio context is the page's around the program, and stays when another program comes: tools/wasm/start.js)
EM_JS(bool, oc4_web_output_open, (void* state, const float* ring, int frames), {
	if (typeof AudioContext === 'undefined' || !parent.oc4Page?.sound)
		return false;
	Module['audioContext'] = parent.oc4Page.sound.open({ memory: wasmMemory.buffer, state, ring, frames });
	autoResumeAudioContext(Module['audioContext']);
	return true;
})

EM_JS(void, oc4_web_output_close, (), {
	parent.oc4Page.sound.close();
})
// clang-format on

namespace oc4::audio
{
	WebOutput::WebOutput(Render render) : m_render(std::move(render))
	{
		if (oc4_web_output_open(m_state, m_ring.data(), kFrames))
			m_thread = std::thread([this] { run(); });
	}

	WebOutput::~WebOutput()
	{
		if (!ok())
			return;
		m_stop = true;
		m_thread.join();
		oc4_web_output_close();
	}

	void WebOutput::run()
	{
		auto& [written, read, started] = m_state;
		while (!m_stop)
		{
			const uint32_t from = read;
			if (written - from + kBlock > kFrames)
			{
				// Until the first click lets the page play, the sounds pass unheard instead of piling up.
				emscripten_futex_wait(&read, from, kBlock * 1000.0 / 48000);
				if (!started)
					read += kBlock;
				continue;
			}
			float* const block = &m_ring[written % kFrames * 2];
			m_render(block, kBlock);
			for (uint32_t i = 0; i < kBlock * 2; ++i)
				block[i] *= m_volume;
			written += kBlock;
		}
	}
}
