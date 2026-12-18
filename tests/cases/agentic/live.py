#!/usr/bin/env python3
"""Verify run-and-report against the editor and its developer window."""
from __future__ import annotations

import argparse
import asyncio
import copy
import json
import os
from pathlib import Path
import subprocess
import sys
import time
import uuid

from visual import check_capture


def interaction_case(case_id: str, steps: list[dict], checkpoints: list[dict] | None = None) -> dict:
    return {"case_id": case_id, "workload": {"kind": "interaction_plan", "plan": {
        "schema": "FlowUi.Agentic.InteractionPlan", "schema_version": "1.0",
        "mode": "common_controls", "window_id": "1", "deadline_ns": "10000000000",
        "limits": {"maximum_frames": "128", "maximum_spans": "128", "maximum_steps": "16",
            "maximum_observations": "256", "maximum_artifact_bytes": "1048576"},
        "content": {"persistence": "redact_text", "record_observations": True},
        "steps": steps}}, "checkpoints": checkpoints or []}


def click(target: str, step_id: str) -> dict:
    return {"step_id": step_id, "operation": "click", "target": {"custom_id": target},
        "expect": ["target_hovered", "target_pressed", "target_released", "layout_completed"]}


def scenario_case(case_id: str, scenario_id: str, fixture_id: str,
                  checkpoints: list[dict] | None = None) -> dict:
    return {"case_id": case_id, "workload": {"kind": "registered_scenario",
        "scenario_id": scenario_id, "revision": "1", "fixture_id": fixture_id, "seed": "17"},
        "checkpoints": checkpoints or []}


def request(cases: list[dict], key: str, visual: bool = False) -> dict:
    return {"schema": "FlowUi.Agentic.VerificationRequest", "schema_version": "1.0",
        "suite_id": "editor.developer", "suite_revision": "1", "idempotency_key": key,
        "execution_timeout_ns": "30000000000", "wait_timeout_ms": 20000,
        "failure_policy": "stop_suite", "cases": cases,
        "evidence": {"policy": "checkpoints_and_failure" if visual else "assertions_only"},
        "limits": {"maximum_cases": 16, "maximum_images": "2" if visual else "0",
            "maximum_snapshot_bytes": "33554432", "maximum_retained_bytes": "67108864",
            "maximum_report_bytes": "65536"},
        "report": {"detail": "all", "include_contact_sheet": False}}


class VerificationSuite:
    def __init__(self, arguments: argparse.Namespace, workspace: Path):
        self.cli = arguments.cli.resolve(strict=True)
        self.editor = arguments.editor.resolve(strict=True)
        self.baseline = arguments.baseline
        self.workspace = workspace
        self.runtime_environment = dict(os.environ)
        if os.name != "nt":
            # The editor and CLI use the same cwd for bounded relative AF_UNIX endpoints.
            self.runtime_environment["TMPDIR"] = "."
        self.store = workspace / ".flowui/agentic/v1"
        self.log_path = workspace / "editor.log"
        self.log_path.parent.mkdir(parents=True, exist_ok=True)
        self.process: subprocess.Popen | None = None
        self.run_id = ""
        self.results: dict = {"checks": [], "measurements": {}}

    def command(self, operation: str, values: dict | None = None,
                expected_code: int = 0) -> dict:
        outgoing = copy.deepcopy(values or {})
        if operation in {"verification.plan", "verification.run"} and "request" in outgoing:
            outgoing["request"].setdefault("instance", self.run_id)
        completed = subprocess.run([str(self.cli), *operation.split("."), "--store", str(self.store),
            "--instance", self.run_id, "--arguments-json", json.dumps(outgoing), "--json"],
            cwd=self.workspace, env=self.runtime_environment,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=30)
        try:
            envelope = json.loads(completed.stdout)
        except json.JSONDecodeError as exception:
            raise AssertionError((operation, completed.returncode, completed.stdout,
                completed.stderr[-2000:])) from exception
        if envelope["schema"] != "FlowUi.Agentic.CommandResult" or envelope["exit_code"] != completed.returncode:
            raise AssertionError(f"Invalid CLI result envelope for {operation}")
        if completed.returncode != expected_code:
            raise AssertionError((operation, envelope,
            self.log_path.read_text(errors="replace")[-4000:]))
        return envelope

    def start(self) -> None:
        with self.log_path.open("wb") as log:
            self.process = subprocess.Popen([str(self.editor), "--agentic-store", str(self.store)],
                cwd=self.workspace, env=self.runtime_environment, stdout=log, stderr=subprocess.STDOUT)
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline:
            if not (self.process.poll() is None):
                raise AssertionError(self.log_path.read_text(errors="replace")[-4000:])
            descriptors = list((self.store / "runtime/instances").glob("*.json"))
            if descriptors:
                if not (len(descriptors) == 1):
                    raise AssertionError('len(descriptors) == 1')
                descriptor = json.loads(descriptors[0].read_text())
                if not (int(descriptor["pid"]) == self.process.pid):
                    raise AssertionError('int(descriptor["pid"]) == self.process.pid')
                self.run_id = descriptor["run_id"]
                return
            time.sleep(0.02)
        raise AssertionError("Editor did not publish its authenticated endpoint")

    def report(self, result: dict) -> dict:
        if "report" in result:
            return result["report"]
        if result.get("schema") == "FlowUi.Agentic.VerificationReport":
            return result
        job_id = result["job_id"]
        deadline = time.monotonic() + 45
        sequence = "0"
        while time.monotonic() < deadline:
            status = self.command("verification.status", {"job_id": job_id,
                "after_sequence": sequence, "wait_timeout_ms": 1000})["result"]
            sequence = status["sequence"]
            if not ("images" not in status and "tree" not in status):
                raise AssertionError(status)
            if status.get("report_published") or status.get("terminal") or \
                    status.get("execution_status") in {"completed", "failed", "canceled", "timeout"} or \
                    status.get("phase") in {"completed", "failed", "canceled", "timeout", "terminal", "sealed"}:
                reported = self.command("verification.report", {"job_id": job_id})["result"]
                return reported.get("report", reported)
        raise AssertionError(f"Verification report did not seal: {job_id}")

    def run(self, workload: dict, *, require_pass: bool = True, expected_code: int = 0) -> dict:
        plan = self.command("verification.plan", {"request": workload})["result"]
        if not plan["feasible"]:
            raise AssertionError(plan)
        admitted = self.command("verification.run", {"request": workload,
            "require_pass": require_pass}, expected_code=expected_code)
        report = self.report(admitted["result"])
        (self.workspace / (workload["idempotency_key"] + ".json")).write_text(json.dumps(report,indent=2))
        return report

    def passed(self, name: str, report: dict) -> None:
        if not (report["execution_status"] == "completed"):
            raise AssertionError(report)
        if not (report["verdict"] == "pass"):
            raise AssertionError(report)
        if not (report["cleanup"]["completed"]):
            raise AssertionError(report)
        if not (int(report["coverage"]["evaluated"]) == int(report["coverage"]["required"]) > 0):
            raise AssertionError(report)
        if not (int(report["coverage"]["failed"]) == 0):
            raise AssertionError(report)
        self.results["checks"].append({"name": name, "job_id": report["job_id"],
            "verdict": report["verdict"], "coverage": report["coverage"]})

    def execute(self, soak_count: int) -> None:
        records = scenario_case("records", "editor.ready", "editor-1000-v1")
        smoke = request([records], "records-assertions-001")
        planned = self.command("verification.plan", {"request": smoke})
        if not (planned["operation_status"] == "completed"):
            raise AssertionError(planned)
        if not (planned["result"]["feasible"]):
            raise AssertionError(planned)
        stale = copy.deepcopy(smoke)
        stale["cases"][0]["workload"]["revision"] = "stale"
        stale_plan = self.command("verification.plan", {"request": stale})["result"]
        if not (stale_plan["feasible"] is False and stale_plan["rejected_reasons"]):
            raise AssertionError(stale_plan)
        unknown = copy.deepcopy(smoke)
        unknown["execute_script"] = "invalid"
        self.command("verification.plan", {"request": unknown}, expected_code=2)
        first = self.run(smoke)
        self.passed("registered semantic assertions", first)
        if not (int(first["evidence"]["image_count"]) == 0):
            raise AssertionError(first)
        if not (int(first["resources"]["readback_reserved_bytes"]) == 0):
            raise AssertionError(first)
        duplicate = copy.deepcopy(smoke)
        duplicate["wait_timeout_ms"] = 1
        duplicate["report"]["detail"] = "failures"
        retried = self.run(duplicate)
        if not (retried["job_id"] == first["job_id"]):
            raise AssertionError((first, retried))
        conflicting = copy.deepcopy(smoke)
        conflicting["suite_revision"] = "2"
        conflict = self.command("verification.run", {"request": conflicting}, expected_code=2)
        if not (conflict["error"]["code"] == "idempotency_conflict"):
            raise AssertionError(conflict)
        self.results["checks"].append({"name": "idempotent retry and response preferences", "passed": True})

        incorrect_seed = copy.deepcopy(records)
        incorrect_seed["workload"]["seed"] = "0"
        rejected_seed = self.run(request([incorrect_seed], "seed-zero-001"), require_pass=False)
        if not (rejected_seed["execution_status"] == "failed" and rejected_seed["verdict"] == "inconclusive"):
            raise AssertionError(rejected_seed)
        if not (rejected_seed["cleanup"]["completed"]):
            raise AssertionError(rejected_seed)
        self.run(request([incorrect_seed], "seed-zero-001"), require_pass=True, expected_code=6)
        self.results["checks"].append({"name": "explicit zero seed reaches registered fixture", "passed": True})

        second_records = copy.deepcopy(records)
        second_records["case_id"] = "records-repeated"
        paginated = self.run(request([records, second_records], "pagination-001"))
        self.passed("sequential resettable cases", paginated)
        first_page = self.command("verification.report", {"job_id": paginated["job_id"], "limit": 1})["result"]
        if not (first_page["truncated"] and first_page["cursor"] and len(first_page["cases"]) == 1):
            raise AssertionError(first_page)
        second_page = self.command("verification.report", {"job_id": paginated["job_id"],
            "limit": 1, "cursor": first_page["cursor"]})["result"]
        if not (second_page["coverage"] == first_page["coverage"] and not second_page["truncated"]):
            raise AssertionError(second_page)
        if not (second_page["cases"][0]["case_id"] != first_page["cases"][0]["case_id"]):
            raise AssertionError('second_page["cases"][0]["case_id"] != first_page["cases"][0]["case_id"]')

        # A field frame consumes hover, its editable child receives the press.
        # Verify routed focus and actual text instead of assuming a button policy.
        navigation = interaction_case("editor-navigation", [
            click("editor.activate", "activate"),
            click("editor.navigate", "open-document"),
            {**click("editor.body", "focus-document"),
                "expect": ["target_hovered", "layout_completed", "text_focused"]},
            {"step_id": "enter-document", "operation": "text.enter", "text": "suite verification",
                "target": {"custom_id": "editor.body"}, "expect": ["text_focused"]}])
        self.passed("batched pointer navigation and editing", self.run(request([navigation], "pointer-001")))
        state = self.state("after-input")
        observe_edit(state, "suite verification", True)
        for mutation in ({"body": "suite verificatioN"}, {"body": "suite verification" * 2}, {"activations": "2"}):
            try:
                observe_edit({**state, **mutation}, "suite verification", True)
            except AssertionError:
                continue
            raise AssertionError(f"Editor oracle accepted inconsistent evidence {mutation}")
        sentinel = interaction_case("caret-check", [
            {"step_id": "insert-sentinel", "operation": "text.enter", "text": "!",
             "target": {"custom_id": "editor.body"}, "expect": ["text_focused"]}])
        self.passed("append at end", self.run(request([sentinel], "sentinel-001")))
        observe_edit(self.state("after-sentinel"), "suite verification!", True)
        restore = interaction_case("restore", [
            {"operation": "key.chord", "keys": [259]},
            click("editor.navigate", "leave-document"),
            click("editor.navigate", "reopen-document")])
        self.passed("preserve edit across reopening",self.run(request([restore], "restore-001")))
        observe_edit(self.state("after-reopen"), "suite verification", False)

        # This fixture owns a closed developer window and resets it after a genuine tab click.
        developer = scenario_case("developer-catalogue", "editor.dev_interface.catalogue",
            "developer-interface-catalogue-v1")
        developer_report = self.run(request([developer], "developer-001"))
        self.passed("developer interface pointer routing and catalogue layout", developer_report)
        observed_frames = [assertion["observed_frame"] for case in developer_report["cases"]
            for assertion in case["assertions"] if "observed_frame" in assertion]
        if not (observed_frames):
            raise AssertionError(developer_report)
        developer_window = observed_frames[0]["window_id"]
        if not (developer_window != "1"):
            raise AssertionError(observed_frames)

        checkpoint = {"checkpoint_id": "records-visible", "trigger": "case_verified",
            "evidence": "image_and_tree"}
        visual_records = scenario_case("records-visual", "editor.ready", "editor-1000-v1", [checkpoint])
        visual_developer = scenario_case("developer-visual", "editor.dev_interface.catalogue",
            "developer-interface-catalogue-v1", [{"checkpoint_id": "catalogue-visible",
                "trigger": "case_verified", "evidence": "image_and_tree", "window_id": developer_window}])
        visual = self.run(request([visual_records, visual_developer], "visual-001", visual=True))
        self.passed("selected image and tree checkpoint", visual)
        if not (int(visual["evidence"]["image_count"]) == 2):
            raise AssertionError(visual)
        for case in visual["cases"]:
            manifest_path = Path(case["manifest"])
            manifest = json.loads(manifest_path.read_text())
            for evidence in case["checkpoints"]:
                image = evidence["image"]
                if not (evidence["tree_artifact"] == image["tree"]["artifact_id"]):
                    raise AssertionError(evidence)
                artifact = next(artifact for artifact in manifest["artifacts"]
                    if artifact["artifact_id"] == evidence["tree_artifact"])
                tree = json.loads((manifest_path.parent / artifact["path"]).read_text())
                for field in ("run_id", "app_tick", "window_id", "window_frame"):
                    if not (tree[field] == image[field]):
                        raise AssertionError((field, tree[field], image[field]))
                if not (tree["generation"] == image["tree"]["generation"]):
                    raise AssertionError('tree["generation"] == image["tree"]["generation"]')
                image_path = self.workspace / f"{case['case_id']}.ppm"
                self.command("artifact.image", {"capture": case["capture_id"], "image": image["image_id"],
                    "format": "ppm", "output": str(image_path)})
                check_capture(image_path, image, tree, self.baseline)
        self.results["offline_job_id"] = visual["job_id"]
        (self.workspace / "visual-report.json").write_text(json.dumps(visual, indent=2) + "\n")

        impossible = interaction_case("deliberate-failure", [{"step_id": "unpressed-button",
            "operation": "assert", "target": {"custom_id": "editor.activate"},
            "expect": ["target_pressed"]}], [{"checkpoint_id": "after-failed-observation",
                "trigger": "case_failed", "evidence": "image_and_tree"}])
        # Retain the genuine negative observation until its unchanged two-second deadline.
        # Immediate presentation can exceed the small positive-plan frame budget first.
        interaction_limits = self.command("interaction.capabilities")["result"]["limits"]
        for limit in ("maximum_frames", "maximum_observations", "maximum_artifact_bytes"):
            impossible["workload"]["plan"]["limits"][limit] = interaction_limits[limit]
        failed = self.run(request([impossible], "failure-001", visual=True), require_pass=False)
        if not (failed["verdict"] == "fail"):
            raise AssertionError(failed)
        if not (int(failed["coverage"]["failed"]) > 0):
            raise AssertionError(failed)
        failure_evidence = failed["cases"][0]["checkpoints"][0]
        if not (failure_evidence["available"] and \
            failure_evidence["temporal_relation"] == "next_eligible_frame_after_failure"):
            raise AssertionError(failed)
        require_pass_failed = self.run(request([impossible], "failure-001", visual=True), require_pass=True, expected_code=7)
        if not (require_pass_failed["job_id"] == failed["job_id"]):
            raise AssertionError(require_pass_failed)
        self.results["checks"].append({"name": "assertion failure preserves successful transport", "passed": True})

        # A long held-input case gives cancellation time to race with real frame delivery.
        held = interaction_case("cancel-held-input", [{"operation": "pointer.move",
            "target": {"custom_id": "editor.activate"}, "expect": ["target_hovered"]},
            {"operation": "pointer.down",
            "target": {"custom_id": "editor.activate"}},
            {"operation": "wait", "frames": "64", "minimum_duration_ns": "20000000000",
                "deadline_ns": "30000000000"}])
        held["workload"]["plan"]["deadline_ns"] = "30000000000"
        held["workload"]["plan"]["limits"].update({"maximum_frames": "2048",
            "maximum_spans": "2048", "maximum_observations": "2048"})
        cancellation = request([held], "cancel-001")
        cancellation["wait_timeout_ms"] = 0
        accepted = self.command("verification.run", {"request": cancellation})["result"]
        cancellation_deadline = time.monotonic() + 5
        while time.monotonic() < cancellation_deadline:
            progress = self.command("verification.status", {"job_id": accepted["job_id"],
                "after_sequence": accepted["sequence"], "wait_timeout_ms": 100})["result"]
            if progress["phase"] == "interaction":
                self.command("verification.status", {"job_id": accepted["job_id"],
                    "after_sequence": progress["sequence"], "wait_timeout_ms": 1000})
                break
            accepted["sequence"] = progress["sequence"]
        self.command("verification.cancel", {"job_id": accepted["job_id"]})
        canceled = self.report(accepted)
        if not (canceled["execution_status"] == "canceled"):
            raise AssertionError(canceled)
        if not (canceled["verdict"] != "pass"):
            raise AssertionError(canceled)
        if not (canceled["cleanup"]["completed"]):
            raise AssertionError(canceled)
        canceled_manifest_path = Path(canceled["cases"][0]["manifest"])
        canceled_manifest = json.loads(canceled_manifest_path.read_text())
        inputs = [json.loads(line) for artifact in canceled_manifest["artifacts"]
            if artifact["artifact_id"].startswith("interaction_inputs")
            for line in (canceled_manifest_path.parent / artifact["path"]).read_text().splitlines()]
        if not (any(record["effective_input"]["buttons_down"] for record in inputs)):
            raise AssertionError(inputs)
        if not (any(record["cleanup"] and not record["effective_input"]["buttons_down"]
            for record in inputs)):
            raise AssertionError(inputs)
        after_cancel = interaction_case("post-cancellation-pointer-routing", [
            click("editor.activate", "activate-after-release")])
        self.passed("input usable after cancellation", self.run(request([after_cancel], "post-cancel-001")))

        samples: list[dict] = []
        self.results["measurements"]["soak_samples"] = samples
        for iteration in range(soak_count):
            started = time.monotonic()
            result = self.run(request([records], f"soak-{iteration:06d}"))
            self.passed(f"soak {iteration}", result)
            if not (int(result["evidence"]["image_count"]) == 0):
                raise AssertionError(result)
            if not (int(result["resources"]["readback_reserved_bytes"]) == 0):
                raise AssertionError(result)
            sample = {"iteration": iteration, "elapsed_seconds": time.monotonic() - started,
                "peak_owned_evidence_bytes": int(result["resources"]["peak_owned_evidence_bytes"]),
                "readback_reserved_bytes": int(result["resources"]["readback_reserved_bytes"])}
            if self.process and Path(f"/proc/{self.process.pid}/status").is_file():
                status = Path(f"/proc/{self.process.pid}/status").read_text()
                for line in status.splitlines():
                    if line.startswith("VmRSS:"):
                        sample["application_rss_bytes"] = int(line.split()[1]) * 1024
            samples.append(sample)
            if (iteration + 1) % 100 == 0:
                print(f"Soak {iteration + 1}/{soak_count} passed; "
                    f"owned evidence peak {sample['peak_owned_evidence_bytes']} bytes; "
                    f"RSS {sample.get('application_rss_bytes', 'unavailable')}", flush=True)
        if soak_count >= 256:
            expired = self.command("verification.run", {"request": smoke}, expected_code=6)
            if not (expired["error"]["code"] == "result_expired"):
                raise AssertionError(expired)
            self.results["checks"].append({"name": "bounded terminal history preserves retry tombstone", "passed": True})
        self.results["measurements"] = {"soak_samples": samples,
            "retained_store_bytes": sum(path.stat().st_size for path in self.store.rglob("*") if path.is_file()),
            "retained_store_files": sum(1 for path in self.store.rglob("*") if path.is_file()),
            "rss_kind": "process resident memory; allocator retention is included"}

    def completed(self, job: dict) -> dict:
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline:
            status = self.command("job.status", {"job_id": job["job_id"]})["result"]
            if status["phase"] == "sealed":
                result = self.command("interaction.query", {"job_id": job["job_id"]})["result"]
                if not (result["execution_succeeded"]):
                    raise AssertionError(result)
                return result
            if status["phase"] in ("failed", "canceled"):
                raise AssertionError(status)
            time.sleep(0.01)
        raise AssertionError(f"Unfinished interaction {job['job_id']}")

    def state(self, phase: str) -> dict:
        query = self.command("action.invoke", {"action_id":"editor.observe", "revision":"1",
            "arguments":{}, "capture": CAPTURE, "idempotency_key":f"read-{phase}"})["result"]
        action = self.completed(query)["action"]
        if not (action["completed"] and action["completion_succeeded"]):
            raise AssertionError(action)
        return action["result"]

    def exercise_cli(self) -> None:
        capabilities = self.command("interaction.capabilities")["result"]
        if not (capabilities["input_control_enabled"] and capabilities["action_control_enabled"]):
            raise AssertionError('capabilities["input_control_enabled"] and capabilities["action_control_enabled"]')
        if not ("editor.observe" in json.dumps(self.command("action.list")["result"])):
            raise AssertionError('"editor.observe" in json.dumps(self.command("action.list")["result"])')
        if not (int(self.state("initial")["activations"]) == 0):
            raise AssertionError('int(self.state("initial")["activations"]) == 0')
        activation = interaction_case("custom-activation", [click("editor.activate","activate")])
        plan = activation["workload"]["plan"]
        activated = self.command("interaction.start", {"plan":plan, "capture":CAPTURE,
            "idempotency_key":"activate-once"})["result"]
        result = self.completed(activated)
        if not (result["assertion_verdict"] == "passed"):
            raise AssertionError(result)
        if not (int(self.state("activated")["activations"]) == 1):
            raise AssertionError('int(self.state("activated")["activations"]) == 1')
        published = self.command("job.status", {"job_id": activated["job_id"]})["result"]
        manifest = json.loads(Path(published["manifest_path"]).read_text())
        retained = next(item for item in manifest["artifacts"] if item["artifact_id"] == "interaction_plan")
        replay = self.command("interaction.start", {"plan_artifact": {"capture": manifest["capture_id"],
            "artifact": retained["artifact_id"], "sha256": retained["sha256"]}, "rebind_run":True,
            "capture":CAPTURE, "idempotency_key":"activate-replay"})["result"]
        if not (self.completed(replay)["plan_digest"] == result["plan_digest"]):
            raise AssertionError('self.completed(replay)["plan_digest"] == result["plan_digest"]')
        if not (int(self.state("replayed")["activations"]) == 2):
            raise AssertionError('int(self.state("replayed")["activations"]) == 2')
        recording = self.command("interaction.record.start", {"window_id":"1", "max_frames":"16",
            "deadline_ns":"5000000000", "include_text":False, "idempotency_key":"record"})["result"]
        self.command("interaction.record.stop", {"job_id":recording["job_id"]})
        if not (int(self.completed(recording)["coverage"]["consumed"]) > 0):
            raise AssertionError('int(self.completed(recording)["coverage"]["consumed"]) > 0')
        asyncio.run(self.exercise_mcp())
        if int(self.state("after-mcp")["activations"]) != 3:
            raise AssertionError("MCP verification must add exactly one activation")
        print("[checkpoint] mcp")

    async def exercise_mcp(self) -> None:
        """Drive a real stdio client and server against the same authenticated editor."""
        try:
            from mcp import ClientSession, StdioServerParameters, stdio_client
        except ImportError as error:
            raise RuntimeError("Install tools/flowui-agent-mcp/requirements.lock in the test interpreter") from error
        adapter = Path(__file__).resolve().parents[3] / "tools/flowui-agent-mcp/src"
        environment = dict(self.runtime_environment)
        paths = [str(adapter), environment.get("PYTHONPATH", "")]
        environment["PYTHONPATH"] = os.pathsep.join(filter(None, paths))
        server = StdioServerParameters(command=sys.executable, cwd=self.workspace, env=environment,
            args=["-B", "-m", "flowui_agent_mcp.server", "--workspace", str(self.workspace), "--cli", str(self.cli)])
        async with stdio_client(server) as streams, ClientSession(*streams) as session:
            await session.initialize()
            tools = {tool.name: tool for tool in (await session.list_tools()).tools}
            if not (tools["flowui_verification_plan"].annotations.read_only_hint and
                    tools["flowui_verification_run"].annotations.destructive_hint):
                raise AssertionError("MCP verification tools lost their mutation annotations")

            async def invoke(tool: str, operation: str, **arguments) -> dict:
                response = await session.call_tool("flowui_verification_" + tool, {
                    "operation": "verification." + operation, "arguments": {"instance": self.run_id, **arguments}},
                    read_timeout_seconds=30)
                envelope = response.structured_content
                if (response.is_error or not envelope or json.loads(response.content[0].text) != envelope
                        or envelope["operation"] != "verification." + operation or envelope["exit_code"] != 0):
                    raise AssertionError(f"MCP {operation} failed or returned inconsistent envelopes: {envelope}")
                return envelope["result"]

            invalid = await session.call_tool("flowui_verification_query", {
                "operation": "verification.run", "arguments": {"instance": self.run_id}}, read_timeout_seconds=10)
            if not invalid.is_error:
                raise AssertionError("MCP accepted a mutation on its read-only query tool")
            activate = interaction_case("mcp-activation", [click("editor.activate", "activate")])
            workload = request([activate], "mcp-activation-001")
            if not (await invoke("plan", "plan", request=workload))["feasible"]:
                raise AssertionError("MCP could not plan an editor activation")
            submission = await invoke("run", "run", request=workload, require_pass=True)
            settled = self.report(submission)
            report = await invoke("query", "report", job_id=settled["job_id"], require_pass=True)
            if report["report_digest"] != settled["report_digest"] or report["run_id"] != self.run_id:
                raise AssertionError("MCP requery selected a different report or editor")
            self.passed("MCP activation and sealed report", report)

    def close(self) -> None:
        if self.process is not None:
            (self.workspace / "stop").touch()
            process, self.process = self.process, None
            try:
                code = process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)
                raise
            if code:
                raise RuntimeError(f"Editor failed during retirement ({code})")

CAPTURE = {"duration_ns":"30000000000", "maximum_expected_tick_cadence":60,
           "sections":{"performance":"omit", "runtime_diagnostics":"omit"},
           "content":{"include_interaction_outcomes":True}}


def observe_edit(actual: dict, expected: str, focused: bool) -> None:
    if not (actual["body"] == expected):
        raise AssertionError((expected,actual))
    if not (int(actual["selected"]) == 42 and actual["writing"]):
        raise AssertionError(actual)
    if not (not actual["selection"] and actual["focused"] == focused):
        raise AssertionError(actual)
    if not (int(actual["activations"]) == 1):
        raise AssertionError(actual)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("editor", type=Path)
    parser.add_argument("case", choices=["live_cli", "verification_live"])
    parser.add_argument("--output-directory", type=Path, required=True)
    parser.add_argument("--soak-count", type=int, default=4)
    parser.add_argument("--baseline", type=Path)
    arguments = parser.parse_args()
    if os.name != "nt" and not os.environ.get("DISPLAY") and not os.environ.get("WAYLAND_DISPLAY"):
        return 77
    if arguments.soak_count < 0:
        parser.error("--soak-count must be nonnegative")
    workspace = arguments.output_directory.resolve() / ("run_" + uuid.uuid4().hex[:12])
    workspace.mkdir(parents=True, mode=0o700)
    suite = VerificationSuite(arguments, workspace)
    try:
        suite.start()
        if arguments.case == "live_cli":
            suite.exercise_cli()
            print("[checkpoint] live_cli")
            return 0
        suite.execute(arguments.soak_count)
        suite.close()
        offline = suite.command("verification.report", {"job_id": suite.results["offline_job_id"]})["result"]
        if not (offline["verdict"] == "pass" and offline["job_id"] == suite.results["offline_job_id"]):
            raise AssertionError(offline)
        suite.results["checks"].append({"name": "sealed report recovery after instance exit", "passed": True})
    finally:
        suite.close()
        (workspace / "verification-live-results.json").write_text(json.dumps(suite.results, indent=2) + "\n")
    print("[checkpoint] verification_live")
    print(f"Editor verification suite passed ({len(suite.results['checks'])} checks); evidence: {workspace}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
