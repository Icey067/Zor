import test from 'node:test';
import assert from 'node:assert/strict';
import { ZorvDoc } from '../dist/index.js';

test('ZorvDoc insert, delete, delta sync, undo/redo, and compactSnapshot', async () => {
  const p1 = await ZorvDoc.create(1n);
  const p2 = await ZorvDoc.create(2n);

  const d1 = p1.insert(0, 'hello world');
  assert.equal(p1.getText(), 'hello world');
  assert.equal(p2.applyDelta(d1) > 0, true);
  assert.equal(p2.getText(), 'hello world');

  const d2 = p1.delete(5, 6);
  assert.equal(p1.getText(), 'hello');
  p2.applyDelta(d2);
  assert.equal(p2.getText(), 'hello');

  const stats = p1.getStats();
  assert.equal(stats.activeChars, 5);
  assert.equal(stats.tombstoneChars, 6);

  const u = p1.undo();
  p2.applyDelta(u);
  assert.equal(p1.getText(), 'hello world');
  assert.equal(p2.getText(), 'hello world');

  const r = p1.redo();
  p2.applyDelta(r);
  assert.equal(p1.getText(), 'hello');
  assert.equal(p2.getText(), 'hello');

  const snap = p1.compactSnapshot();
  const p3 = await ZorvDoc.create(3n);
  assert.equal(p3.applyCompactSnapshot(snap), true);
  assert.equal(p3.getText(), 'hello');
  assert.equal(p3.getStats().tombstoneChars, 0);

  p1.destroy();
  p2.destroy();
  p3.destroy();
});
