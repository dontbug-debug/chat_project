CC=gcc
CFLAGS=-Wall -Wextra -O2 -pthread

# Which Python to embed/link against. Override when building inside a venv, e.g.:
#   PYTHON="$VIRTUAL_ENV/bin/python3" ./build.sh
PYTHON ?= python3

APP=chat_app

OBJS=main.o server.o client.o netutil.o py_ai.o

# GNU Make chooses the *first* target as the default goal; keep `all` first.
all: $(APP)

# Always derive embed flags from the selected interpreter (venv-safe).
# build.sh regenerates this file before building; `make` alone will generate it if missing.
PY_CFLAGS :=
PY_LDFLAGS :=
PY_SITE_PACKAGES :=
-include python_embed_flags.mk

python_embed_flags.mk chat_py_site_packages.h: scripts/emit_python_embed_flags.py
	"$(PYTHON)" scripts/emit_python_embed_flags.py python_embed_flags.mk chat_py_site_packages.h

LDFLAGS=-pthread

.PHONY: all clean distclean

ai_runtime.inc: ai_runtime.py
	xxd -i "$<" > "$@"

py_ai.o: py_ai.c py_ai.h ai_runtime.inc python_embed_flags.mk chat_py_site_packages.h
	$(CC) $(CFLAGS) $(PY_CFLAGS) -c py_ai.c

main.o: main.c
	$(CC) $(CFLAGS) -c main.c

server.o: server.c netutil.h py_ai.h
	$(CC) $(CFLAGS) -c server.c

client.o: client.c netutil.h
	$(CC) $(CFLAGS) -c client.c

netutil.o: netutil.c netutil.h
	$(CC) $(CFLAGS) -c netutil.c

$(APP): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS) $(LDFLAGS) $(PY_LDFLAGS)

clean:
	-rm -f *.o $(APP) ai_runtime.inc python_embed_flags.mk chat_py_site_packages.h

distclean: clean
	-rm -rf dist
