# A referee in a container (referee.mjs): the engine only. It is built from a folder with oc4core.js, oc4core.wasm (oc4core_mod.* for mods with
# BULL's core), python and referee.mjs; nothing of the game is in it. Whoever runs it has their own copy of the game and mounts it, read only:
#   docker run -d --init --restart on-failure --read-only --tmpfs /tmp --cap-drop ALL --security-opt no-new-privileges --memory 1500m
#     -v "<folder of Civilization IV: Beyond the Sword>:/civ4:ro" [-v "<folder with the mods>:/mods:ro"]
#     -e OC4_REFEREE='<link from the lobby>' openciv4-referee [--mods /mods]
# Nothing is kept in it: the server has the game's save. No port is opened: it reaches out.
FROM node:26-slim
COPY --chown=root:root . /opt/openciv4
USER node
ENV OC4_CIV4_DIR=/civ4
ENTRYPOINT ["node", "/opt/openciv4/referee.mjs"]
