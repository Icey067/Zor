from zorv import ZorvDoc


def main() -> None:
    p1 = ZorvDoc(client_id=1)
    p2 = ZorvDoc(client_id=2)

    d_base = p1.insert(0, "hello")
    p2.apply_delta(d_base)

    d1 = p1.insert(5, " world")
    d2 = p2.insert(0, ">> ")

    p1.apply_delta(d2)
    p2.apply_delta(d1)

    assert p1.get_text() == p2.get_text(), f"Diverged: {p1.get_text()!r} != {p2.get_text()!r}"
    assert p1.get_text() == ">> hello world", f"Unexpected text: {p1.get_text()!r}"

    u1 = p1.undo()
    p2.apply_delta(u1)
    assert p1.get_text() == p2.get_text() == ">> hello"

    p1.close()
    p2.close()
    print("Python zorv-py convergence smoke test PASSED")


if __name__ == "__main__":
    main()
