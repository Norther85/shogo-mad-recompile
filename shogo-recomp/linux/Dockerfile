# The Shogo 2.2 dedicated server (lifted ShogoSrv.exe on win32hle) in a
# container. Build context: the folder holding pcrecomp/ and
# shogo-recomp/, after the server modules were lifted on Windows (see
# README.md "Build"):
#
#   docker build -f shogo-recomp/linux/Dockerfile -t shogosrv .
#
# The image holds only the server binary, made from the C lifted on your
# machine -- keep it to yourself, like the generated sources. Your Shogo files
# are never copied in: mount them at run time (docker-compose.yml):
#   /game     your Shogo 2.2 folder (Client.exe, SHOGO.REZ, SHOGOP3.REZ ...), read-only
#   /rebased  the six relocated modules from shogo-recomp/work/rebased, read-only
#   /config   optional: a ShogoSrv.cfg to use instead of the built-in one

FROM debian:bookworm-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends gcc libc6-dev && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY pcrecomp/runtime/recomp32 pcrecomp/runtime/recomp32
COPY pcrecomp/runtime/win32hle pcrecomp/runtime/win32hle
COPY shogo-recomp/linux shogo-recomp/linux
COPY shogo-recomp/src/recomp/gen/ShogoSrv shogo-recomp/src/recomp/gen/ShogoSrv
COPY shogo-recomp/src/recomp/gen/server shogo-recomp/src/recomp/gen/server
COPY shogo-recomp/src/recomp/gen/CSHELL shogo-recomp/src/recomp/gen/CSHELL
COPY shogo-recomp/src/recomp/gen/CRES shogo-recomp/src/recomp/gen/CRES
COPY shogo-recomp/src/recomp/gen/OBJECT shogo-recomp/src/recomp/gen/OBJECT
COPY shogo-recomp/src/recomp/gen/SRES shogo-recomp/src/recomp/gen/SRES
COPY shogo-recomp/src/recomp/gen/recomp_dispatch_server.c shogo-recomp/src/recomp/gen/recomp_funcs.h shogo-recomp/src/recomp/gen/
RUN bash shogo-recomp/linux/build.sh /out 2>&1 | grep -v "^== " | tail -5 && test -x /out/shogosrv-linux

FROM debian:bookworm-slim
COPY --from=build /out/shogosrv-linux /opt/shogo/shogosrv-linux
COPY shogo-recomp/linux/ShogoSrv.cfg /opt/shogo/ShogoSrv.cfg
COPY shogo-recomp/linux/docker-entrypoint.sh /opt/shogo/docker-entrypoint.sh
RUN chmod +x /opt/shogo/docker-entrypoint.sh /opt/shogo/shogosrv-linux
# 27888: the game (ShogoSrv.cfg "Port", 0 = 27888); 28037: GameSpy queries (port + 149)
EXPOSE 27888/udp 28037/udp
WORKDIR /srv
ENTRYPOINT ["/opt/shogo/docker-entrypoint.sh"]
