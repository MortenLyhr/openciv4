# The multiplayer server in a container, for x64 and ARM. The folder it is built from (tools/server/image.sh stages it): server-amd64 and
# server-arm64 (oc4server), game (the game in WebAssembly, with Python's library), web (the browser version), mods. Only the first two and
# Node are a processor's own. There is no shell in it. The game's own files are never in it: who sets the server up sends the rules with
# the browser, and they are kept in /data.
FROM node:26-slim AS node

FROM gcr.io/distroless/cc-debian13
ARG TARGETARCH
COPY --from=node /usr/local/bin/node /usr/local/bin/node
COPY --from=node /usr/lib/*-linux-gnu/libatomic.so.1 /usr/lib/
COPY --from=node /usr/local/LICENSE /usr/local/share/licenses/node
COPY server-$TARGETARCH /opt/openciv4/server
COPY game /opt/openciv4/game
COPY web /opt/openciv4/web
COPY mods /opt/openciv4/mods
COPY --chown=10001:10001 data /data
USER 10001:10001
VOLUME /data
EXPOSE 8710
HEALTHCHECK --interval=30s --timeout=6s --start-period=60s CMD ["/opt/openciv4/server", "--healthy"]
ENTRYPOINT ["/opt/openciv4/server", "--listen", "0.0.0.0:8710", "--data", "/data", "--node", "/usr/local/bin/node", "--game", "/opt/openciv4/game/oc4core.js", "--web", "/opt/openciv4/web", "--mods", "/opt/openciv4/mods"]
