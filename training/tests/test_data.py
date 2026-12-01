# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

import numpy as np
import pytest

from tests.synthetic import FRAMES_PER_ROW, write_video
from ttrally_training.data import (
    WORK_FOLDER,
    DataError,
    Rally,
    row_labels,
    select_library_videos,
    select_videos,
)
from ttrally_training.train import split


def test_rows_are_labelled_by_their_frame():
    frames = np.array([0, 6, 12, 18, 24])
    labels = row_labels(frames, [Rally(6, 13), Rally(24, 30)])
    assert labels.tolist() == [0, 1, 1, 0, 1]


def test_only_completely_reviewed_videos_with_features_are_used(tmp_path):
    rallies = write_video(tmp_path, "done", 1500, seed=1)
    write_video(tmp_path, "half", 1500, seed=2, review="incomplete")
    write_video(tmp_path, "new", 1500, seed=3, review="missing")
    (tmp_path / "annotations" / "no_features.csv").write_text(
        (tmp_path / "annotations" / "done.csv").read_text())
    (tmp_path / "annotations" / "no_features.review.csv").write_text(
        (tmp_path / "annotations" / "done.review.csv").read_text())

    selection = select_videos(tmp_path / "features", tmp_path / "annotations")

    assert [v.video_id for v in selection.videos] == ["done"]
    assert "1 of 2 items open" in selection.skipped["half"]
    assert selection.skipped["new"] == "review not started"
    assert "no features" in selection.skipped["no_features"]
    video = selection.videos[0]
    # every rally counts, including the ones flagged let and aborted_toss
    assert len(video.rallies) == len(rallies)
    expected_rows = sum((end - start + 1) // FRAMES_PER_ROW for start, end in rallies)
    assert video.labels.sum() == expected_rows


def test_features_of_different_model_variants_are_not_mixed(tmp_path):
    write_video(tmp_path, "a", 1000, seed=1)
    write_video(tmp_path, "b", 1000, seed=2, model="fake-backbone")
    with pytest.raises(DataError, match="differ in model"):
        select_videos(tmp_path / "features", tmp_path / "annotations")


def test_ignored_sections_are_masked_and_are_no_rallies(tmp_path):
    rallies = write_video(tmp_path, "late", 1500, seed=4, ignore=(0, 599))
    video = select_videos(tmp_path / "features", tmp_path / "annotations").videos[0]
    assert len(video.rallies) == len(rallies)
    assert video.ignored == [Rally(0, 599)]
    assert video.mask[:100].sum() == 0  # rows of frames 0..599
    assert video.mask[100:].min() == 1
    assert video.labels[:100].sum() == 0



def test_library_videos_are_named_by_match_day(tmp_path):
    write_video(tmp_path / "day 1" / WORK_FOLDER, "a", 1000, seed=1)
    write_video(tmp_path / "day 1" / WORK_FOLDER, "b", 1000, seed=2)
    write_video(tmp_path / "day 2" / WORK_FOLDER, "a", 1000, seed=3, review="incomplete")
    write_video(tmp_path / WORK_FOLDER, "shared", 1000, seed=4)  # not a match day
    (tmp_path / "day 3").mkdir()

    selection = select_library_videos(tmp_path)
    assert [v.video_id for v in selection.videos] == ["day 1/a", "day 1/b"]
    assert list(selection.skipped) == ["day 2/a"]

    chosen = select_library_videos(tmp_path, ["day 1/b"]).videos
    assert [v.video_id for v in chosen] == ["day 1/b"]

    training, validation = split(selection, ["day 1/b"])
    assert [v.video_id for v in training] == ["day 1/b"]
    assert [v.video_id for v in validation] == ["day 1/a"]
    with pytest.raises(DataError, match="review incomplete"):
        split(selection, ["day 2/a"])
    with pytest.raises(DataError, match="no video key"):
        select_library_videos(tmp_path, ["a"])


def test_refined_rallies_stand_in_for_missing_or_unfinished_labels(tmp_path):
    work = tmp_path / "day" / WORK_FOLDER
    write_video(work, "aligned", 1000, seed=1)
    write_video(work, "refined_only", 1000, seed=2)
    write_video(work, "both_open", 1000, seed=3, review="incomplete")
    # refine writes the same label format to refined/; move or copy the labels there
    refined = work / "refined"
    refined.mkdir()
    annotations = work / "annotations"
    for name in ("refined_only.csv", "refined_only.review.csv"):
        (annotations / name).rename(refined / name)
    for name in ("both_open.csv", "both_open.review.csv"):
        (refined / name).write_text((annotations / name).read_text())
    # complete labels win over refined ones
    (refined / "aligned.csv").write_text((refined / "refined_only.csv").read_text())
    (refined / "aligned.review.csv").write_text(
        (refined / "refined_only.review.csv").read_text())

    selection = select_library_videos(tmp_path)

    sources = {v.video_id: v.label_source for v in selection.videos}
    assert sources == {"day/aligned": "annotations", "day/refined_only": "refined"}
    assert selection.skipped["day/both_open"] == (
        "review incomplete (1 of 2 items open) in annotations")
