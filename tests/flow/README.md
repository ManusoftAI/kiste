# Flow tests

Everyday use of the box, end to end, over HTTP only. Nothing inside the server is patched; only the edges are fake:
the agent programs (`bin/fake-agent` plays `claude` and `docker`), the model libraries (`stubs/`) and the Pocket TTS
service. Each scenario in `scenarios.py` starts its own server and leaves a record (HTTP answers, agent calls, spoken
texts, files), compared with `golden/<name>.json`.

The same scenarios run against any version of the server, which is how a refactoring is proven harmless:

    pytest tests/flow                          this folder
    FLOW_ROOT=/other/checkout pytest tests/flow
    FLOW_WRITE=1 pytest tests/flow             accept the current behaviour (read the diff before committing!)

The golden records started as those of the last version before the modular server. Since then every intended change is
part of them.
