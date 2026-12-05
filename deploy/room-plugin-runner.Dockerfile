FROM python:3.12-slim
RUN install -d -o 10001 -g 10001 -m 0700 /run/room-plugin-ipc \
    && touch /run/room-plugin-ipc/.keep
COPY room-plugin-runner.py /app/room-plugin-runner.py
USER 10001:10001
ENTRYPOINT ["python", "-I", "-B", "/app/room-plugin-runner.py"]
