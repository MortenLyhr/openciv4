#include "audio/WebOutput.h"

#include <emscripten/em_js.h>
#include <emscripten/threading.h>

EM_JS_DEPS(oc4_web_output, "$autoResumeAudioContext");

// clang-format off
EM_JS(bool, oc4_web_output_open, (void* state, const float* ring, int frames), {
	if (typeof AudioContext === 'undefined')
		return false;
	const context = Module['audioContext'] = new AudioContext({ sampleRate: 48000 });
	const processor = () => registerProcessor('oc4', class extends AudioWorkletProcessor {
		constructor({ processorOptions: { memory, state, ring, frames } }) {
			super();
			this.state = new Int32Array(memory, state, 3);
			this.ring = new Float32Array(memory, ring, frames * 2);
			Atomics.store(this.state, 2, 1);
		}
		process(inputs, [[left, right]]) {
			const read = Atomics.load(this.state, 1);
			const count = Math.min(left.length, (Atomics.load(this.state, 0) - read) | 0);
			for (let i = 0; i < count; ++i) {
				const at = (read + i) * 2 & this.ring.length - 1;
				left[i] = this.ring[at];
				right[i] = this.ring[at + 1];
			}
			Atomics.add(this.state, 1, count);
			Atomics.notify(this.state, 1);
			return true;
		}
	});
	const url = URL.createObjectURL(new Blob(['(' + processor + ')()'], { type: 'text/javascript' }));
	context.audioWorklet.addModule(url).then(() => {
		const processorOptions = { memory: wasmMemory.buffer, state, ring, frames };
		new AudioWorkletNode(context, 'oc4', { numberOfInputs: 0, outputChannelCount: [2], processorOptions }).connect(context.destination);
	}).catch(e => console.error('no sound:', e)).finally(() => URL.revokeObjectURL(url));
	autoResumeAudioContext(context);
	return true;
})

EM_JS(void, oc4_web_output_close, (), {
	Module['audioContext'].close();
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
