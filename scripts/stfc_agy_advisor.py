#!/usr/bin/env python3
"""Headless Antigravity (agy) strategy advisor for STFCTool.

Zero third-party dependencies (Python stdlib only).
Injects a compact digest of data/player_data/dashboard.json + prior strategy
into `agy --output-format json --json-schema ... --print=...`, validates the
structured output, and atomically writes data/player_data/ai_strategy.json
for live reload inside the FTXUI TUI.

Usage:
  python3 scripts/stfc_agy_advisor.py                    # Refresh strategy
  python3 scripts/stfc_agy_advisor.py --ask "Question?"  # Live Q&A
"""

from __future__ import annotations

import argparse
import datetime
import json
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parent.parent
PLAYER_DATA_DIR = ROOT / "data" / "player_data"
DASHBOARD_PATH = PLAYER_DATA_DIR / "dashboard.json"
STRATEGY_PATH = PLAYER_DATA_DIR / "ai_strategy.json"
SCHEMA_PATH = ROOT / "scripts" / "strategy_schema.json"

QA_SCHEMA = {
    "type": "object",
    "properties": {
        "answer": {
            "type": "string",
            "description": "Direct, number-grounded answer in 1-3 short plain-text sentences (no markdown formatting).",
        },
        "bullets": {
            "type": "array",
            "items": {"type": "string"},
            "description": "0 to 4 short concrete supporting bullets with exact numbers or next steps.",
        },
    },
    "required": ["answer", "bullets"],
}


def load_json(path: Path, default: Any = None) -> Any:
    if not path.exists():
        return default
    try:
        with path.open("r", encoding="utf-8") as f:
            return json.load(f)
    except Exception:
        return default


def save_json(path: Path, data: Any) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".tmp")
    with tmp.open("w", encoding="utf-8") as f:
        json.dump(data, f, indent=2)
    tmp.replace(path)


def build_context_digest(dash: dict[str, Any], prev_strategy: dict[str, Any] | None) -> dict[str, Any]:
    """Extract a high-signal, compact digest from dashboard.json for prompt injection."""
    fleet = dash.get("fleet", {})
    research = dash.get("research", {})
    officers = dash.get("officers", {})
    buildings = dash.get("buildings", {})

    digest: dict[str, Any] = {
        "meta": dash.get("meta", {}),
        "ops_next": dash.get("ops_next", {}),
        "speedups": dash.get("speedups", {}),
        "materials": dash.get("materials", {}),
        "deltas": dash.get("deltas", {}),
        "checklist": [
            {
                "id": c.get("id"),
                "priority": c.get("priority"),
                "title": c.get("title"),
                "detail": c.get("detail"),
                "done": c.get("done"),
                "auto_verified": c.get("auto_verified"),
            }
            for c in dash.get("checklist", [])
        ],
        "fleet": {
            "anchors": fleet.get("anchors", [])[:12],
            "catchup": fleet.get("catchup", [])[:10],
            "miners": fleet.get("miners", [])[:8],
            "completed_count": fleet.get("completed_count", 0),
        },
        "research": {
            "prime_currencies": research.get("prime_currencies", []),
            "fc_skill_points": research.get("fc_skill_points", []),
            "top_primes": research.get("top_primes", [])[:10],
            "top_ops_research": research.get("top_ops_research", [])[:10],
        },
        "officers": {
            "ready_promote": officers.get("ready_promote", [])[:12],
            "close_r5": officers.get("close_r5", [])[:8],
            "tech": {
                k: v
                for k, v in officers.get("tech", {}).items()
                if k != "unbuilt_ready"
            },
        },
        "buildings": {
            "stragglers": buildings.get("stragglers", [])[:10],
            "lagging_specialty": buildings.get("lagging_specialty", [])[:10],
            "fkr": buildings.get("fkr", []),
        },
        "history_recent": dash.get("history", [])[-5:],
    }

    if prev_strategy and isinstance(prev_strategy, dict) and prev_strategy.get("headline"):
        digest["previous_strategy"] = {
            "generated_at": prev_strategy.get("generated_at", ""),
            "synced_at": prev_strategy.get("synced_at", ""),
            "headline": prev_strategy.get("headline", ""),
            "lanes": prev_strategy.get("lanes", {}),
            "actions": [
                {"priority": a.get("priority"), "title": a.get("title")}
                for a in prev_strategy.get("actions", [])[:8]
            ],
        }

    return digest


def invoke_agy(
    prompt: str,
    schema_arg: str,
    effort: str,
    timeout: str,
    model: str | None = None,
) -> tuple[dict[str, Any], dict[str, Any]]:
    """Run headless `agy` and return (structured_output, envelope)."""
    agy_bin = shutil.which("agy") or "/usr/bin/agy"
    if not Path(agy_bin).exists():
        raise RuntimeError(f"agy binary not found at {agy_bin}")

    cmd = [
        agy_bin,
        "--output-format",
        "json",
        "--effort",
        effort,
        "--print-timeout",
        timeout,
        "--disable-slash-commands",
        "--json-schema",
        schema_arg,
    ]
    if model:
        cmd.extend(["--model", model])
    cmd.append(f"--print={prompt}")

    proc = subprocess.run(
        cmd,
        cwd=str(ROOT),
        capture_output=True,
        text=True,
        check=False,
    )

    if proc.returncode != 0:
        err_text = (proc.stderr or proc.stdout or "").strip()
        last_line = err_text.splitlines()[-1] if err_text else f"exit code {proc.returncode}"
        raise RuntimeError(f"agy failed ({proc.returncode}): {last_line}")

    raw = proc.stdout.strip()
    if not raw:
        raise RuntimeError("agy returned empty stdout")

    # Handle any accidental preamble lines before the final JSON object
    envelope: dict[str, Any] | None = None
    try:
        envelope = json.loads(raw)
    except json.JSONDecodeError:
        for line in reversed(raw.splitlines()):
            line = line.strip()
            if line.startswith("{") and line.endswith("}"):
                try:
                    envelope = json.loads(line)
                    break
                except json.JSONDecodeError:
                    continue
    if not isinstance(envelope, dict):
        raise RuntimeError("Failed to parse agy JSON envelope")

    if envelope.get("status") not in (None, "SUCCESS"):
        raise RuntimeError(f"agy status={envelope.get('status')}")

    structured = envelope.get("structured_output")
    if structured is None:
        resp_text = envelope.get("response", "")
        if isinstance(resp_text, str) and resp_text.strip():
            structured = json.loads(resp_text)
    if not isinstance(structured, dict):
        raise RuntimeError("agy did not return structured JSON object")

    return structured, envelope


def run_strategy_refresh(
    dash: dict[str, Any],
    prev: dict[str, Any] | None,
    effort: str,
    timeout: str,
    model: str | None,
) -> str:
    if not SCHEMA_PATH.exists():
        raise RuntimeError(f"Missing schema: {SCHEMA_PATH}")

    digest = build_context_digest(dash, prev)
    prompt = (
        "You are an expert Star Trek Fleet Command (STFC) G6 endgame strategist.\n"
        "Analyze ONLY the live account JSON below. Do not read workspace files or run tools.\n"
        "Rules:\n"
        "- Ground every claim in exact numbers from the JSON (Ops N+1 costs incl. Sigma tokens, "
        "6* Ore/Crystal/Gas refined & raw, ships, Primes, FC SP, ready promotions, deltas).\n"
        "- Flag any drift from prior strategy or checklist (e.g. spending 6* Ore before Ops gate, "
        "sitting FC Skill Points, low raw Crystal/Gas reserves, unpromoted officers waiting for SLB).\n"
        "- Keep all strings crisp, plain-text (no markdown asterisks/backticks), and terminal-friendly.\n"
        "- Order actions 1..N with highest-ROI / prerequisite-first sequencing.\n\n"
        f"ACCOUNT_DATA_JSON:\n{json.dumps(digest, separators=(',', ':'))}\n"
    )

    structured, envelope = invoke_agy(
        prompt=prompt,
        schema_arg=str(SCHEMA_PATH),
        effort=effort,
        timeout=timeout,
        model=model,
    )

    meta = dash.get("meta", {})
    ops_next = dash.get("ops_next", {})
    now_iso = datetime.datetime.now(datetime.timezone.utc).isoformat()
    duration_s = float(envelope.get("duration_seconds") or 0.0)

    qa_history = []
    if isinstance(prev, dict) and isinstance(prev.get("qa_history"), list):
        qa_history = prev["qa_history"][-15:]

    out_doc = {
        "generated_at": now_iso,
        "synced_at": meta.get("synced_at", ""),
        "ops_level": meta.get("ops_level", 0),
        "target_ops": ops_next.get("target_ops", 0),
        "duration_seconds": round(duration_s, 1),
        "conversation_id": envelope.get("conversation_id", ""),
        "headline": structured.get("headline", ""),
        "progress_summary": structured.get("progress_summary", []),
        "drift_alerts": structured.get("drift_alerts", []),
        "lanes": structured.get("lanes", {}),
        "actions": structured.get("actions", []),
        "qa_history": qa_history,
    }
    save_json(STRATEGY_PATH, out_doc)

    n_act = len(out_doc["actions"])
    headline = str(out_doc["headline"])[:80]
    return f"Strategy updated ({duration_s:.1f}s, {n_act} actions): {headline}"


def run_ask(
    question: str,
    dash: dict[str, Any],
    prev: dict[str, Any] | None,
    effort: str,
    timeout: str,
    model: str | None,
) -> str:
    digest = build_context_digest(dash, prev)
    prompt = (
        "You are an expert Star Trek Fleet Command (STFC) G6 endgame strategist.\n"
        "Answer the player's question using ONLY the live account JSON below. "
        "Do not read workspace files or run tools.\n"
        "Be direct, concrete, and number-grounded. Plain text only (no markdown symbols).\n\n"
        f"QUESTION: {question}\n\n"
        f"ACCOUNT_DATA_JSON:\n{json.dumps(digest, separators=(',', ':'))}\n"
    )

    structured, envelope = invoke_agy(
        prompt=prompt,
        schema_arg=json.dumps(QA_SCHEMA, separators=(",", ":")),
        effort=effort,
        timeout=timeout,
        model=model,
    )

    now_iso = datetime.datetime.now(datetime.timezone.utc).isoformat()
    duration_s = float(envelope.get("duration_seconds") or 0.0)
    answer = str(structured.get("answer", "")).strip()
    bullets = [str(b).strip() for b in structured.get("bullets", []) if str(b).strip()]

    doc: dict[str, Any] = dict(prev) if isinstance(prev, dict) else {}
    if not doc.get("synced_at"):
        doc["synced_at"] = dash.get("meta", {}).get("synced_at", "")
    if not doc.get("ops_level"):
        doc["ops_level"] = dash.get("meta", {}).get("ops_level", 0)
    if not doc.get("target_ops"):
        doc["target_ops"] = dash.get("ops_next", {}).get("target_ops", 0)

    qa_history = list(doc.get("qa_history", [])) if isinstance(doc.get("qa_history"), list) else []
    qa_history.append(
        {
            "timestamp": now_iso,
            "question": question,
            "answer": answer,
            "bullets": bullets,
            "duration_seconds": round(duration_s, 1),
        }
    )
    doc["qa_history"] = qa_history[-15:]
    save_json(STRATEGY_PATH, doc)

    short_ans = answer.replace("\n", " ")[:90]
    return f"agy answered ({duration_s:.1f}s): {short_ans}"


def main() -> int:
    parser = argparse.ArgumentParser(description="STFCTool headless agy advisor")
    parser.add_argument("--ask", type=str, default=None, help="Ask an ad-hoc question against live account data")
    parser.add_argument("--effort", type=str, default=None, help="agy effort level (low, medium, high)")
    parser.add_argument("--timeout", type=str, default=None, help="agy print timeout (e.g. 120s, 180s)")
    parser.add_argument("--model", type=str, default=None, help="Optional agy model override")
    args = parser.parse_args()

    dash = load_json(DASHBOARD_PATH)
    if not isinstance(dash, dict) or not dash.get("meta"):
        print("Error: data/player_data/dashboard.json not found — press [u] first", file=sys.stderr)
        return 1

    prev = load_json(STRATEGY_PATH, default={})

    try:
        if args.ask is not None:
            q = args.ask.strip()
            if not q:
                print("Error: empty question", file=sys.stderr)
                return 1
            effort = args.effort or "low"
            timeout = args.timeout or "120s"
            summary = run_ask(q, dash, prev, effort=effort, timeout=timeout, model=args.model)
        else:
            effort = args.effort or "medium"
            timeout = args.timeout or "180s"
            summary = run_strategy_refresh(dash, prev, effort=effort, timeout=timeout, model=args.model)
    except Exception as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 1

    print(summary)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
