# line.py <port> <to port> <ms one way> [megabits a second towards players]: a line with a delay between two programs here, as the internet has it (tools/spike/rounds.sh)
import asyncio, sys, time
port, to, ms = int(sys.argv[1]), int(sys.argv[2]), float(sys.argv[3]) / 1000; rate = float(sys.argv[4]) * 125000 if len(sys.argv) > 4 else 0
async def pump(r, w, rate):
	q, free = asyncio.Queue(), 0
	async def out():
		while True:
			at, data = await q.get()
			if (d := at - time.monotonic()) > 0: await asyncio.sleep(d)
			if data is None: break
			w.write(data); await w.drain()
		try: w.close()
		except OSError: pass
	task = asyncio.create_task(out())
	try:
		while data := await r.read(65536):
			now = time.monotonic(); free = max(free, now) + (len(data) / rate if rate else 0); await q.put((free + ms, data))
	except OSError: pass
	await q.put((time.monotonic() + ms, None)); await task
async def one(r, w):
	import socket
	r2, w2 = await asyncio.open_connection('127.0.0.1', to)
	for x in (w, w2): x.get_extra_info('socket').setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
	await asyncio.gather(pump(r, w2, 0), pump(r2, w, rate))
async def main(): await (await asyncio.start_server(one, '127.0.0.1', port)).serve_forever()
asyncio.run(main())
