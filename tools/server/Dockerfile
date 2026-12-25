# The multiplayer server in a container. The folder it is built from (tools/server/image.sh stages it): server (oc4server), game
# (oc4core, its game core, Python 2.7), web (the browser version), mods. The game's own files are never in it: who sets the server
# up sends the rules with the browser, and they are kept in /data.
FROM ubuntu:24.04
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates libssl3t64 && rm -rf /var/lib/apt/lists/* \
	&& useradd --uid 10001 --no-create-home --shell /usr/sbin/nologin openciv4 && install -d -o openciv4 /data
COPY . /opt/openciv4
USER openciv4
VOLUME /data
EXPOSE 8710
HEALTHCHECK --interval=30s --timeout=6s --start-period=60s CMD ["/opt/openciv4/server", "--healthy"]
ENTRYPOINT ["/opt/openciv4/server", "--listen", "0.0.0.0:8710", "--data", "/data", "--game", "/opt/openciv4/game/oc4core", "--web", "/opt/openciv4/web", "--mods", "/opt/openciv4/mods"]
