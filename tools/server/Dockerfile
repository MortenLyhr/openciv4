# The multiplayer server in a container, for x64 and ARM: one program (oc4server), a processor's own. It is built from the folder that
# tools/server/image.sh stages. There is no shell in it and nothing of the game: players have that from the page (page.mjs) and their own copy.
FROM gcr.io/distroless/static-debian13
ARG TARGETARCH
COPY server-$TARGETARCH /opt/openciv4/server
COPY --chown=10001:10001 data /data
USER 10001:10001
VOLUME /data
EXPOSE 8710
HEALTHCHECK --interval=30s --timeout=6s --start-period=30s CMD ["/opt/openciv4/server", "--healthy"]
ENTRYPOINT ["/opt/openciv4/server", "--listen", "0.0.0.0:8710", "--data", "/data"]
