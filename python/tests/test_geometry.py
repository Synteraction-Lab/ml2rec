"""Poses and the camera model, against answers worked out by hand or by OpenCV."""

import numpy as np
import pytest

from ml2rec.geometry import CameraModel, Pose, ProjectionFlag, multiply, rotate

S = np.sqrt(0.5)
TURN_Y = np.array([0, S, 0, S])  # 90 degrees about y
TURN_X = np.array([S, 0, 0, S])


def camera(distortion=(0, 0, 0, 0, 0)):
    return CameraModel(1440, 1080, (1134.0, 1133.0), (721.0, 545.5), distortion)


# As on the headset, with larger tangential terms, so their order shows.
DISTORTED = camera((0.108785219, -0.40050754, -0.01378, 0.01811, 0.42805329))


def test_rotations():
    np.testing.assert_allclose(rotate(TURN_Y, np.array([0, 0, -1.0])), [-1, 0, 0], atol=1e-12)
    np.testing.assert_allclose(rotate(TURN_X, np.array([0, 1.0, 0])), [0, 0, 1], atol=1e-12)
    v = np.array([0.3, -0.5, 0.8])
    np.testing.assert_allclose(
        rotate(multiply(TURN_Y, TURN_X), v), rotate(TURN_Y, rotate(TURN_X, v)), atol=1e-12
    )


def test_a_chain_of_poses():
    T_world_head = Pose(np.array([1.0, 2, 3]), TURN_Y)
    T_head_camera = Pose(np.array([0, 0.1, 0]), TURN_X)
    p = np.array([0, 1.0, 0])  # in the head: (0, 0.1, 1); in the world: z points along x
    np.testing.assert_allclose((T_world_head @ T_head_camera).points(p), [2, 2.1, 3], atol=1e-12)
    back = (T_world_head @ T_head_camera).inverse()
    np.testing.assert_allclose(back.points(np.array([2, 2.1, 3])), p, atol=1e-12)
    np.testing.assert_allclose(T_world_head.directions(np.array([0, 0, 1.0])), [1, 0, 0], atol=1e-9)


def test_arrays_of_poses():
    poses = Pose(np.array([[1.0, 0, 0], [0, 1, 0]]), np.stack([TURN_Y, TURN_X]))
    p = np.array([[0, 0, -1.0], [0, 1, 0]])
    np.testing.assert_allclose(poses.points(p), [[0, 0, 0], [0, 1, 1]], atol=1e-12)
    np.testing.assert_allclose((poses.inverse() @ poses).txyz_m, 0, atol=1e-12)
    np.testing.assert_allclose(poses[1].points(p[1]), [0, 1, 1], atol=1e-12)


def test_a_pose_that_is_not_set_is_nan():
    table = {
        "T_a_b_txyz_m": np.array([[1.0, 2, 3], [0, 0, 0]]),
        "T_a_b_qxyzw": np.array([[0, 0, 0, 1.0001], [0, 0, 0, 0]]),
    }
    pose = Pose.from_columns(table, "T_a_b")
    np.testing.assert_allclose(np.linalg.norm(pose.qxyzw[0]), 1, atol=1e-12)
    np.testing.assert_array_equal(pose.txyz_m[0], [1, 2, 3])
    assert np.isnan(pose.txyz_m[1]).all() and np.isnan(pose.qxyzw[1]).all()


def test_the_camera_looks_along_minus_z_with_y_up():
    pixels, flags = camera().project([[0, 0, -2], [0.2, 0, -2], [0, 0.2, -2]])
    np.testing.assert_allclose(pixels, [[721, 545.5], [721 + 113.4, 545.5], [721, 545.5 - 113.3]])
    assert not flags.any()


def test_distortion_in_magic_leaps_order():
    """The pixels are from cv2.projectPoints, whose camera has y down and z forwards."""
    pixels, flags = DISTORTED.project([[0.3, 0.2, -1], [-0.4, -0.1, -2], [-0.5, -0.35, -1]])
    expected = [[1072.26997219, 311.27515153], [496.13631864, 601.22081621]]
    np.testing.assert_allclose(pixels, [*expected, [173.37649751, 928.03289967]], atol=1e-6)
    assert not flags.any()


@pytest.mark.parametrize("model", [camera(), DISTORTED])
def test_unproject_is_the_inverse_of_project(model):
    x, y = np.meshgrid(np.linspace(0, 1439, 25), np.linspace(0, 1079, 19))
    pixels = np.stack([x.ravel(), y.ravel()], axis=1)
    directions, flags = model.unproject(pixels)
    assert not flags.any()
    np.testing.assert_allclose(np.linalg.norm(directions, axis=1), 1, atol=1e-12)
    back, flags = model.project(directions * 3.7)
    assert not flags.any()
    np.testing.assert_allclose(back, pixels, atol=1e-8)


def assert_only_nan(values, flags, flag):
    assert list(flags) == [flag] * len(flags)
    assert np.isnan(values).all()


def test_points_behind_the_camera():
    points = [[0, 0, 1], [0.1, 0.1, 2], [0.1, 0, 0], [0, 0, 0]]
    assert_only_nan(*camera().project(points), ProjectionFlag.BEHIND)


def test_the_picture_ends_at_the_edges_of_its_outer_pixels():
    f, (cx, cy) = 1134.0, (721.0, 545.5)

    def point(u, v):
        return [(u - cx) / f, -(v - cy) / 1133.0, -1]

    inside = [point(-0.49, 0), point(1439.49, 1079), point(0, -0.49), point(3, 1079.49)]
    assert not camera().project(inside)[1].any()
    outside = [point(-0.51, 0), point(1439.51, 1079), point(0, -0.51), point(3, 1079.51)]
    assert_only_nan(*camera().project(outside), ProjectionFlag.OUTSIDE_IMAGE)


def test_points_where_the_distortion_folds_back():
    """With k1 = -0.4 the radius grows up to sqrt(1 / 1.2) = 0.913, then shrinks."""
    folding = CameraModel(1440, 1080, (400.0, 400.0), (720.0, 540.0), (-0.4, 0, 0, 0, 0))
    _, flags = folding.project([[0.91, 0, -1], [0, 0.91, -1]])
    assert not flags.any()
    # These would land inside the picture, where nearer points belong.
    assert_only_nan(
        *folding.project([[0.92, 0, -1], [0, 1.2, -1], [-1.5, 0, -1], [1.7, 0, -1]]),
        ProjectionFlag.NOT_INVERTIBLE,
    )


def test_tangential_distortion_folds_back_too():
    tangential = CameraModel(1440, 1080, (400.0, 400.0), (720.0, 540.0), (0, 0, 0, -0.2, 0))
    # x (1 - 0.6 x) grows up to x = 0.833.
    assert not tangential.project([[0.83, 0, -1]])[1].any()
    assert_only_nan(*tangential.project([[0.84, 0, -1]]), ProjectionFlag.NOT_INVERTIBLE)


def test_pixels_that_no_point_projects_to():
    folding = CameraModel(1440, 1080, (400.0, 400.0), (720.0, 540.0), (-0.4, 0, 0, 0, 0))
    edge = 400 * 0.9128709 * (1 - 0.4 / 1.2)  # the largest radius there is, 243.4 px
    assert not folding.unproject([[720 + edge - 0.1, 540]])[1].any()
    assert_only_nan(
        *folding.unproject([[720 + edge + 0.1, 540], [720, 10]]), ProjectionFlag.NOT_INVERTIBLE
    )


def test_pixels_outside_the_picture():
    assert_only_nan(*camera().unproject([[-1, 5], [5, 1080]]), ProjectionFlag.OUTSIDE_IMAGE)


def test_input_that_is_not_finite():
    assert_only_nan(*camera().project([[np.nan, 0, -1], [0, 0, -np.inf]]), ProjectionFlag.NO_INPUT)
    assert_only_nan(*camera().unproject([[np.nan, 5], [5, np.inf]]), ProjectionFlag.NO_INPUT)


def test_nothing_is_projected_from_nothing():
    pixels, flags = camera().project(np.zeros((0, 3)))
    assert pixels.shape == (0, 2) and flags.shape == (0,)
