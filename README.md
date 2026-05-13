## chat_app (single binary)

Build:

```sh
./build.sh
```

Run:

```sh
./dist/chat_app server 5000
./dist/chat_app client 127.0.0.1 5000 Alice
```

Python deps (still required on the target machine for HF model + torch):

```sh
pip install -r dist/requirements.txt
```

The Python AI runtime is embedded inside `chat_app` as bytes (`ai_runtime.py` → `ai_runtime.inc`).

Cleanup:

```sh
make clean      # removes *.o, chat_app, ai_runtime.inc
make distclean  # also removes dist/
```
