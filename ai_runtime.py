from __future__ import annotations

import os
import threading
from collections import deque

import torch
from transformers import AutoModelForCausalLM, AutoTokenizer

_lock = threading.Lock()
_tokenizer = None
_model = None

_memory: deque[str] = deque(maxlen=int(os.environ.get("CHAT_AI_MEMORY_TURNS", "8")))

SYSTEM_PROMPT = (
    "You paraphrase the user's latest text by swapping several content words for natural synonyms.\n"
    "Hard rules:\n"
    "- Reply with exactly ONE line (no quotes, no role labels, no preamble).\n"
    "- The line must NOT be identical to the user's message (ignore case; collapse spaces when comparing).\n"
    "- Change multiple nouns/verbs/adjectives/adverbs when you can; keep facts, entities, and intent.\n"
    "- Do not answer questions; only paraphrase the message you were given.\n"
    "Example:\n"
    "User: The cat sat on the mat.\n"
    "Assistant: The feline rested on the rug.\n"
)


def _norm_for_compare(s: str) -> str:
    return " ".join(s.lower().split())


def _load_model() -> tuple[AutoTokenizer, AutoModelForCausalLM]:
    global _tokenizer, _model
    if _tokenizer is not None and _model is not None:
        return _tokenizer, _model

    model_id = os.environ.get("CHAT_AI_MODEL", "Qwen/Qwen3-0.6B")
    tokenizer = AutoTokenizer.from_pretrained(model_id, trust_remote_code=True)

    if torch.cuda.is_available():
        bf16_ok = getattr(torch.cuda, "is_bf16_supported", lambda: False)()
        dtype = torch.bfloat16 if bf16_ok else torch.float16
        model = AutoModelForCausalLM.from_pretrained(
            model_id,
            trust_remote_code=True,
            torch_dtype=dtype,
            device_map="auto",
        )
    elif getattr(torch.backends, "mps", None) and torch.backends.mps.is_available():
        model = AutoModelForCausalLM.from_pretrained(
            model_id,
            trust_remote_code=True,
            torch_dtype=torch.float32,
        )
        model = model.to("mps")
    else:
        model = AutoModelForCausalLM.from_pretrained(
            model_id,
            trust_remote_code=True,
            torch_dtype=torch.float32,
        )
        model = model.to("cpu")

    model.eval()
    _tokenizer = tokenizer
    _model = model
    return tokenizer, model


def init_runtime() -> None:
    # Explicit init hook for C embedding (optional).
    _load_model()


def _apply_template(tokenizer: AutoTokenizer, user_text: str) -> str:
    messages = [
        {"role": "system", "content": SYSTEM_PROMPT},
        {"role": "user", "content": user_text},
    ]
    try:
        return tokenizer.apply_chat_template(
            messages,
            tokenize=False,
            add_generation_prompt=True,
            enable_thinking=False,
        )
    except TypeError:
        return tokenizer.apply_chat_template(
            messages,
            tokenize=False,
            add_generation_prompt=True,
        )


def _generate(tokenizer, model, prompt: str) -> str:
    inputs = tokenizer(prompt, return_tensors="pt")
    dev = next(model.parameters()).device
    inputs = {k: v.to(dev) for k, v in inputs.items()}

    pad_id = tokenizer.pad_token_id
    if pad_id is None:
        pad_id = tokenizer.eos_token_id

    with torch.no_grad():
        out = model.generate(**inputs, max_new_tokens=256, pad_token_id=pad_id)

    in_len = inputs["input_ids"].shape[1]
    gen = out[0][in_len:]
    prof = tokenizer.decode(gen, skip_special_tokens=True).strip()
    prof = " ".join(prof.split())
    return prof


def transform(text: str, tone: str = "synonyms") -> str:
    # `tone` kept for compatibility; synonym mode ignores it.
    _ = tone
    with _lock:
        if not text.strip():
            return text

        tokenizer, model = _load_model()

        mem_lines = "\n".join(list(_memory)[-8:]) if _memory else ""
        mem_block = (
            f"Conversation context (most recent last):\n{mem_lines}\n\n" if mem_lines else ""
        )

        user_payload = (
            mem_block
            + "Paraphrase the Message line using synonyms. Output only the paraphrase.\n"
            + "If there is conversation context, keep the same topic and stance.\n\n"
            + f"Message: {text}"
        )

        prompt = _apply_template(tokenizer, user_payload)
        prof = _generate(tokenizer, model, prompt)

        if (
            prof
            and text.strip()
            and _norm_for_compare(prof) == _norm_for_compare(text)
        ):
            retry_payload = (
                user_payload
                + "\n\nIMPORTANT: Your previous answer repeated the Message verbatim. "
                "Respond again with a different paraphrase; change several words."
            )
            prompt = _apply_template(tokenizer, retry_payload)
            prof = _generate(tokenizer, model, prompt)

        if not prof:
            return text
        low = prof.strip().lower()
        if low in {"professional", "formal", "casual", "funny", "friendly", "synonyms"} and len(low) <= 12:
            return text

        t = " ".join(text.split())
        p = " ".join(prof.split())
        _memory.append(f"- user: {t}")
        _memory.append(f"- rewritten: {p}")
        return prof if prof else text
