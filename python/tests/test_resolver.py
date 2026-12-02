"""The resolver against the cases it shares with the C# one, and the registry's copies."""

import copy
import json

import pytest
from conftest import REPO

from ml2rec.resolver import ConfigError, load_presets, load_registry, parse, resolve

REGISTRY = REPO / "registry"
CASES = json.loads((REGISTRY / "resolver_cases.json").read_text())["cases"]


@pytest.mark.parametrize("case", CASES, ids=[c["name"] for c in CASES])
def test_resolves_as_the_shared_case_says(case):
    def config():
        return parse(case["json"]) if "json" in case else case["config"]

    if "errors" in case:
        with pytest.raises(ConfigError) as e:
            resolve(config())
        assert e.value.errors == case["errors"]
    else:
        resolved = resolve(config())
        assert resolved == case["resolved"]
        assert list(resolved["streams"]) == list(case["resolved"]["streams"])


@pytest.mark.parametrize("name", ["registry.json", "presets.json"])
def test_the_package_has_the_registry(name):
    copy = REPO / "python/src/ml2rec/data" / name
    assert copy.read_bytes() == (REGISTRY / name).read_bytes()


@pytest.mark.parametrize("preset", load_presets())
def test_every_preset_resolves(preset):
    resolved = resolve({"version": 1, "preset": preset})
    assert resolved["warnings"] == []
    assert set(load_presets()[preset]["streams"]) <= set(resolved["streams"])


def test_a_resolved_configuration_resolves_to_itself():
    resolved = resolve({"version": 1, "preset": "cv_mr"})
    again = resolve({"version": 1, "streams": resolved["streams"]})
    assert again["streams"] == resolved["streams"]


def test_the_registry_names_only_what_it_has():
    registry = load_registry()
    streams = registry["streams"]
    for entry in streams.values():
        named = [*entry.get("needs_streams", []), *entry.get("same_options", {})]
        assert set(named) <= set(streams)
        assert set(entry.get("needs_session", {})) <= set(registry["session"])
        assert "rate_option" not in entry or entry["rate_option"] in entry["options"]
    for output in registry["outputs"].values():
        assert set(output["needs"] + output.get("improved_by", [])) <= set(streams)


def test_does_not_change_what_it_is_given():
    config = {"version": 1, "preset": "cv_mr", "streams": {"rgb_cv": {"width": 640}}}
    before = json.dumps(config), json.dumps(load_presets())
    presets = load_presets()
    resolve(config, presets=presets)
    assert (json.dumps(config), json.dumps(presets)) == before


def test_an_output_warns_without_what_improves_it():
    registry = copy.deepcopy(load_registry())
    registry["outputs"]["gaze_ray_in_world"]["improved_by"] = ["imu_left_gyroscope"]
    config = {
        "version": 1,
        "streams": {"eye_gaze": {}, "head_pose": {}},
        "outputs": ["gaze_ray_in_world"],
    }
    resolved = resolve(config, registry=registry)
    assert resolved["warnings"] == ["outputs.gaze_ray_in_world: better with imu_left_gyroscope"]
