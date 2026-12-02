"""docs/configuration.md is what tools/registry_doc.py writes from the registry."""

import copy
import sys

import pytest
from conftest import REPO

from ml2rec.resolver import load_presets, load_registry

sys.path.insert(0, str(REPO / "tools"))
from registry_doc import render  # noqa: E402


def test_the_page_is_what_the_registry_says():
    page = (REPO / "docs" / "configuration.md").read_text()
    assert page == render(), "out of date: run python tools/registry_doc.py"


def test_the_page_names_every_stream_option_output_and_preset():
    page = render()
    registry = load_registry()
    for name, entry in registry["streams"].items():
        assert f"### `{name}`" in page
        for option in entry.get("options", {}):
            assert f"| `{option}` |" in page
    for name in [*registry["session"], *registry["outputs"], *load_presets()]:
        assert f"| `{name}` |" in page


@pytest.mark.parametrize("where", ["streams", "options", "session", "outputs"])
def test_an_entry_without_a_description_stops_it(where):
    registry = copy.deepcopy(load_registry())
    entry = {
        "streams": registry["streams"]["eye_gaze"],
        "options": registry["streams"]["head_pose"]["options"]["rate_hz"],
        "session": registry["session"]["resume_after_sleep"],
        "outputs": registry["outputs"]["gaze_ray_in_world"],
    }[where]
    del entry["description"]
    with pytest.raises(KeyError, match="description"):
        render(registry)
