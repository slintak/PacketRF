from mgmt import protocol
from mgmt.mock_device import MockDeviceModel


def test_root_schema_catalog_has_groups() -> None:
    model = MockDeviceModel()
    code, envelope = model.handle("/schema")
    assert code == 69
    assert envelope[protocol.RESPONSE_STATUS] == protocol.STATUS_OK
    assert envelope[protocol.RESPONSE_KIND] == protocol.KIND_SCHEMA_CATALOG
    groups = envelope[protocol.PAYLOAD_GROUPS]
    assert isinstance(groups, list)
    assert "system" in groups


def test_interface_set_updates_model_state() -> None:
    model = MockDeviceModel()
    changed_code, changed = model.handle("/interface/np2/set", args={"enabled": False, "mtu": 1200, "gateway": 0x0A000001})
    assert changed_code == 68
    assert changed[protocol.RESPONSE_KIND] == protocol.KIND_DATA
    payload = changed[protocol.PAYLOAD_VALUES]
    assert payload["enabled"] is False
    assert payload["mtu"] == 1200
    assert payload["gateway"] == 0x0A000001

    read_code, read = model.handle("/interface/np2/status")
    assert read_code == 69
    read_payload = read[protocol.PAYLOAD_VALUES]
    assert read_payload["enabled"] is False
    assert read_payload["mtu"] == 1200
    assert read_payload["gateway"] == 0x0A000001


def test_unknown_path_returns_not_found() -> None:
    model = MockDeviceModel()
    code, envelope = model.handle("/unknown/path")
    assert code == 132
    assert envelope[protocol.RESPONSE_STATUS] == protocol.STATUS_ERROR
    assert envelope[protocol.RESPONSE_ERROR_DETAIL] == "not_found"
