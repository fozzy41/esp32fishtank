# Tidepool fleet server image.
# Build context: the server/ folder (docker-compose.yml does this for you).
FROM python:3.12-slim

ENV PYTHONDONTWRITEBYTECODE=1 \
    PYTHONUNBUFFERED=1 \
    PIP_NO_CACHE_DIR=1 \
    FLEET_STATE_FILE=/data/fleet-state.json

WORKDIR /app
COPY pyproject.toml README.md ./
COPY tidepool_fleet ./tidepool_fleet
RUN pip install .

# Runs as root inside the container: BlueZ's D-Bus policy lets root talk to
# bluetoothd without extra setup. The container only gets the host's D-Bus
# socket and a read-only Docker socket (see docker-compose.yml).
VOLUME ["/data"]
EXPOSE 8787
HEALTHCHECK --interval=60s --timeout=5s --start-period=60s --retries=3 \
  CMD python -c "import urllib.request,sys; urllib.request.urlopen('http://127.0.0.1:8787/api/health', timeout=4)" || exit 1
ENTRYPOINT ["fleet"]
CMD ["run", "-c", "/config/config.yaml"]
