"""The learning helper remembers a whole round of riddles, otherwise the same ones come again."""
from kiste.conversation import HistoryMemory
from kiste.server import KIDS_IDLE_MIN, KIDS_TURNS


def test_a_round_of_riddles_is_remembered():
    memory = HistoryMemory(KIDS_IDLE_MIN, KIDS_TURNS)
    for n in range(40):
        memory.remember(f"riddle {n}", "comb", None)
    assert [q for q, _ in memory.history()] == [f"riddle {n}" for n in range(10, 40)]
