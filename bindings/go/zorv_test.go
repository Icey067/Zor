package zorv

import "testing"

func TestConvergence(t *testing.T) {
	p1 := NewDoc(1)
	defer p1.Close()
	p2 := NewDoc(2)
	defer p2.Close()

	base := p1.Insert(0, "hello")
	p2.ApplyDelta(base)

	d1 := p1.Insert(5, " world")
	d2 := p2.Insert(0, ">> ")

	p1.ApplyDelta(d2)
	p2.ApplyDelta(d1)

	if p1.Text() != p2.Text() {
		t.Fatalf("diverged: %q != %q", p1.Text(), p2.Text())
	}
	if p1.Text() != ">> hello world" {
		t.Fatalf("unexpected text: %q", p1.Text())
	}

	u1 := p1.Undo()
	p2.ApplyDelta(u1)
	if p1.Text() != ">> hello" || p2.Text() != ">> hello" {
		t.Fatalf("undo diverged: %q vs %q", p1.Text(), p2.Text())
	}
}
