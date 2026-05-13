# chat_app (single binary)

A small multi-user chat program: one machine runs a **TCP server**, and every other participant runs a **client** that connects to that server. Messages do not go client-to-client directly; the server receives each line, optionally runs it through an embedded Python + Hugging Face “synonym rewrite” model, then **broadcasts** the result to everyone who is connected.

## What you need

- **C toolchain**: `gcc` or `clang`, plus `make`
- **`xxd`** (often from Vim or Xcode Command Line Tools on macOS)
- **Python 3** with the packages in `requirements.txt` (PyTorch and friends are used when the AI path is active)

The Python runtime (`ai_runtime.py`) is embedded into the binary at build time as `ai_runtime.inc`, but the **same Python environment** must still be able to import `torch` and related packages when you run `chat_app`, or the server will fall back to echoing the original text without rewriting.

## Build

From the project root:

```sh
chmod +x ./build.sh
./build.sh
```

**macOS / multiple Pythons:** build with the same interpreter you will use at runtime (so embedded code and `torch` match). Examples:

```sh
python3 -m venv .venv
source .venv/bin/activate
pip install -r requirements.txt
./build.sh
```

Or point the build at a specific Python:

```sh
PYTHON="$HOME/torch-env/bin/python3" ./build.sh
```

If packaging fails because Torch is missing for the selected Python, install deps first (`pip install -r requirements.txt`). Advanced: skip the torch preflight with `./build.sh --no-torch-check` (not recommended unless you know why).

This produces `dist/chat_app`, `dist/requirements.txt`, and a short `dist/README.md`.

## How peers connect

1. **Choose the host**  
   One computer runs the server. Everyone else needs that host’s **IP address** and the **same port number** you pass to the server.

2. **Start the server** (on the host):

   ```sh
   ./dist/chat_app server 5000
   ```

   If you omit the port, the default is **5000**. If you see `bind: Address already in use`, pick another free port (for example `5001`) and use that port everywhere below.

3. **Start each client** (on the same machine for testing, or on other machines on the LAN):

   ```sh
   ./dist/chat_app client <SERVER_IP> <PORT> <username>
   ```

   Examples:

   - **All on one machine:** use `127.0.0.1` (or `localhost` if your system resolves it to IPv4):

     ```sh
     ./dist/chat_app client 127.0.0.1 5000 Alice
     ./dist/chat_app client 127.0.0.1 5000 Bob
     ```

   - **Different machines on the same network:** use the server’s LAN IP (often something like `192.168.x.x`). The **port** must match the server (e.g. both use `5000`). Ensure firewalls allow inbound TCP on that port to the server process.

4. **What happens on connect**  
   The client sends the **username as the first line** after the TCP connection comes up. The server stores it and shows a join message to the operator. Up to **32** clients can be connected at once.

5. **Python on every client machine**  
   If you copy only `dist/chat_app`, you still need a suitable Python install and `pip install -r dist/requirements.txt` on each machine that runs a **client** or the **server**, because the embedded AI stack loads at runtime.

## How to send messages

- After you connect, type a line and press **Enter** to send it to the server.
- The server formats each message (from a client or from the server’s own stdin) roughly as:

  `From <name> | Original: <your text> | Synonyms: <rewritten text>`

  and sends that single line to **all** connected clients. Everyone sees the same broadcast.

- **Server operator:** the terminal where `chat_app server …` is running also accepts lines after `Server>`; those are broadcast the same way (shown as `Server` instead of `From <username>`).

### Tone / synonym style

You can steer the rewrite with a **`/tone`** command. Supported patterns include:

- `/tone <tone>: <message>`
- `/tone <tone> <message>`
- `<message> /tone <tone>`

If no tone is parsed, the default tone label used internally is `synonyms`.

### Leaving

- **Client:** type `/quit` and press Enter. That disconnects you from the server.
- **Server:** type `/quit` at the server console. That shuts down the server and notifies clients.

## Run (quick copy-paste)

After a successful build and `pip install -r dist/requirements.txt` on the machines that will run the app:

```sh
./dist/chat_app server 5000
./dist/chat_app client 127.0.0.1 5000 Alice
```

## Model download and configuration

On first use, model weights may download from Hugging Face. You can override the default model id with:

```sh
export CHAT_AI_MODEL="Qwen/Qwen3-0.6B"
```

(Default in code is `Qwen/Qwen3-0.6B` if the variable is unset.)

## Cleanup

```sh
make clean      # removes *.o, chat_app, ai_runtime.inc
make distclean  # also removes dist/
```

Note: `./build.sh` recreates the `dist/` directory.
