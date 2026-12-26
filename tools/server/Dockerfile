# The multiplayer server in a container, for x64 and ARM. The folder it is built from (tools/server/image.sh stages it): server-amd64 and
# server-arm64 (oc4server, all that is a processor's own) and web (the browser version with its mods). There is no shell in it, and nothing
# of the game: each player's browser has it from their own copy.
FROM gcr.io/distroless/static-debian13
ARG TARGETARCH
COPY server-$TARGETARCH /opt/openciv4/server
COPY web /opt/openciv4/web
COPY --chown=10001:10001 data /data
USER 10001:10001
VOLUME /data
EXPOSE 8710
HEALTHCHECK --interval=30s --timeout=6s --start-period=30s CMD ["/opt/openciv4/server", "--healthy"]
ENTRYPOINT ["/opt/openciv4/server", "--listen", "0.0.0.0:8710", "--data", "/data", "--web", "/opt/openciv4/web"]
