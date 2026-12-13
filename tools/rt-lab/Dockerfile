FROM python:3.12-slim-bookworm
RUN apt-get update \
    && apt-get install -y --no-install-recommends gh ca-certificates \
    && rm -rf /var/lib/apt/lists/* \
    && install -d -m 0700 /state
WORKDIR /opt/rift86
COPY gateway.py nas_worker.py ./
ENTRYPOINT ["python3", "-B", "/opt/rift86/nas_worker.py"]
