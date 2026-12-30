"""test_clock: a time source a test can stop, for the integration tests. Not part of the component.

Its time platform, time.py, reads the computer's clock, as the host platform's time source does, until a test calls
set_has_time(false): from then on it reads as a board with no time.
"""
