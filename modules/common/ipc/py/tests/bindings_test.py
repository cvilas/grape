#!/usr/bin/env python3
# =================================================================================================
# Copyright (C) 2025 GRAPE Contributors
# =================================================================================================
"""Tests the Python bindings of grape::ipc"""

import faulthandler
import os
import threading
import time
import uuid

import grape_ipc_py as ipc

TIMEOUT = 5.0


def make_topic() -> ipc.Topic:
    topic = ipc.Topic()
    topic.name = f"ipc_py_test_{uuid.uuid4().hex}"
    topic.type_name = "byte"
    return topic


def test_large_message():
    """A large message arrives intact"""
    topic = make_topic()
    received = []
    is_received = threading.Event()

    def on_data(sample):
        received.append((sample.data(), sample.info.publisher.id, sample.info.type_name))
        is_received.set()

    matched_publishers = []
    publisher = ipc.RawPublisher(topic)
    subscriber = ipc.RawSubscriber(
        topic,
        ipc.QoS.BestEffort,
        on_data,
        lambda match: matched_publishers.append(match.remote_entity.id),
    )
    deadline = time.monotonic() + TIMEOUT
    while not (publisher.get_subscriber_count() and subscriber.get_publisher_count()):
        assert time.monotonic() < deadline, "No match"
        time.sleep(0.01)

    payload = os.urandom(1920 * 1080 * 3)
    assert publisher.publish(payload)
    assert is_received.wait(TIMEOUT), "No data"
    data, publisher_id, type_name = received[0]
    assert data == payload
    assert type_name == topic.type_name
    assert matched_publishers == [publisher_id]


def test_endpoint_lifetime_during_callback():
    """Endpoints can be created and destroyed while a callback runs"""
    topic = make_topic()
    is_started = threading.Event()

    def on_match(_):
        is_started.set()
        time.sleep(0.1)  # lets other threads run

    publisher = ipc.RawPublisher(topic, on_match)
    subscriber = ipc.RawSubscriber(topic, ipc.QoS.BestEffort, lambda _: None)
    assert is_started.wait(TIMEOUT), "No match"
    other_publisher = ipc.RawPublisher(make_topic())
    del other_publisher, publisher, subscriber


if __name__ == "__main__":
    faulthandler.dump_traceback_later(30, exit=True)  # fails instead of hanging on a deadlock
    ipc.init(ipc.Config())
    test_large_message()
    test_endpoint_lifetime_during_callback()
