import { useEffect, useImperativeHandle, useRef, forwardRef } from 'react';
import { Annotation, EditorState, StateEffect, StateField, type Range } from '@codemirror/state';
import { Decoration, EditorView, WidgetType, keymap, lineNumbers, highlightActiveLine } from '@codemirror/view';
import { defaultKeymap, history, historyKeymap } from '@codemirror/commands';
import { markdown } from '@codemirror/lang-markdown';
import { oneDark } from '@codemirror/theme-one-dark';

export interface LocalTextChange {
  fromA: number;
  toA: number;
  inserted: string;
}

export interface RemotePeerCursor {
  peerId: string;
  cursor: number;
  color: string;
}

export interface EditorPaneHandle {
  applyRemoteText: (nextText: string) => void;
  setInitialText: (text: string) => void;
}

interface EditorPaneProps {
  initialText: string;
  remotePeers: RemotePeerCursor[];
  onLocalChanges: (changes: LocalTextChange[]) => void;
  onCursorChange: (offset: number) => void;
}

export const remoteSyncAnnotation = Annotation.define<boolean>();

const setRemoteCursorsEffect = StateEffect.define<RemotePeerCursor[]>();

class RemoteCursorWidget extends WidgetType {
  constructor(private readonly peer: RemotePeerCursor) {
    super();
  }

  eq(other: RemoteCursorWidget): boolean {
    return (
      other.peer.peerId === this.peer.peerId &&
      other.peer.cursor === this.peer.cursor &&
      other.peer.color === this.peer.color
    );
  }

  toDOM(): HTMLElement {
    const wrapper = document.createElement('span');
    wrapper.className = 'cm-remote-cursor';
    wrapper.style.setProperty('--peer-color', this.peer.color);

    const label = document.createElement('span');
    label.className = 'cm-remote-cursor-label';
    label.textContent = this.peer.peerId.slice(0, 8);
    wrapper.appendChild(label);
    return wrapper;
  }

  ignoreEvent(): boolean {
    return true;
  }
}

function buildCursorDecorations(peers: RemotePeerCursor[], docLength: number): DecorationSetType {
  const sorted = [...peers]
    .map((p) => ({ ...p, cursor: Math.max(0, Math.min(docLength, p.cursor)) }))
    .sort((a, b) => a.cursor - b.cursor);

  const ranges: Range<Decoration>[] = sorted.map((peer) =>
    Decoration.widget({
      widget: new RemoteCursorWidget(peer),
      side: 1,
    }).range(peer.cursor),
  );

  return Decoration.set(ranges);
}

type DecorationSetType = ReturnType<typeof Decoration.set>;

const remoteCursorsField = StateField.define<DecorationSetType>({
  create() {
    return Decoration.none;
  },
  update(decorations, tr) {
    for (const effect of tr.effects) {
      if (effect.is(setRemoteCursorsEffect)) {
        return buildCursorDecorations(effect.value, tr.newDoc.length);
      }
    }
    if (tr.docChanged) {
      return decorations.map(tr.changes);
    }
    return decorations;
  },
  provide: (field) => EditorView.decorations.from(field),
});

function computeMinimalDiff(
  prev: string,
  next: string,
): { from: number; to: number; insert: string } | null {
  if (prev === next) {
    return null;
  }
  let start = 0;
  const minLen = Math.min(prev.length, next.length);
  while (start < minLen && prev.charCodeAt(start) === next.charCodeAt(start)) {
    start += 1;
  }
  let prevEnd = prev.length;
  let nextEnd = next.length;
  while (prevEnd > start && nextEnd > start && prev.charCodeAt(prevEnd - 1) === next.charCodeAt(nextEnd - 1)) {
    prevEnd -= 1;
    nextEnd -= 1;
  }
  return {
    from: start,
    to: prevEnd,
    insert: next.slice(start, nextEnd),
  };
}

export const EditorPane = forwardRef<EditorPaneHandle, EditorPaneProps>(function EditorPane(
  { initialText, remotePeers, onLocalChanges, onCursorChange },
  ref,
) {
  const containerRef = useRef<HTMLDivElement | null>(null);
  const viewRef = useRef<EditorView | null>(null);
  const onLocalChangesRef = useRef(onLocalChanges);
  const onCursorChangeRef = useRef(onCursorChange);

  onLocalChangesRef.current = onLocalChanges;
  onCursorChangeRef.current = onCursorChange;

  useImperativeHandle(
    ref,
    () => ({
      applyRemoteText(nextText: string) {
        const view = viewRef.current;
        if (!view) {
          return;
        }
        const currentText = view.state.doc.toString();
        const diff = computeMinimalDiff(currentText, nextText);
        if (!diff) {
          return;
        }
        view.dispatch({
          changes: diff,
          annotations: remoteSyncAnnotation.of(true),
        });
      },
      setInitialText(text: string) {
        const view = viewRef.current;
        if (!view) {
          return;
        }
        const currentText = view.state.doc.toString();
        if (currentText === text) {
          return;
        }
        view.dispatch({
          changes: { from: 0, to: currentText.length, insert: text },
          annotations: remoteSyncAnnotation.of(true),
        });
      },
    }),
    [],
  );

  useEffect(() => {
    const container = containerRef.current;
    if (!container) {
      return;
    }

    const updateListener = EditorView.updateListener.of((update) => {
      if (update.docChanged && !update.transactions.some((tr) => tr.annotation(remoteSyncAnnotation))) {
        const edits: LocalTextChange[] = [];
        update.changes.iterChanges((fromA, toA, _fromB, _toB, inserted) => {
          edits.push({
            fromA,
            toA,
            inserted: inserted.toString(),
          });
        });
        if (edits.length > 0) {
          onLocalChangesRef.current(edits);
        }
      }

      if (update.selectionSet || update.docChanged) {
        const head = update.state.selection.main.head;
        onCursorChangeRef.current(head);
      }
    });

    const state = EditorState.create({
      doc: initialText,
      extensions: [
        lineNumbers(),
        highlightActiveLine(),
        history(),
        keymap.of([...defaultKeymap, ...historyKeymap]),
        markdown(),
        oneDark,
        remoteCursorsField,
        updateListener,
        EditorView.lineWrapping,
      ],
    });

    const view = new EditorView({
      state,
      parent: container,
    });
    viewRef.current = view;

    return () => {
      view.destroy();
      viewRef.current = null;
    };
  }, []);

  useEffect(() => {
    const view = viewRef.current;
    if (!view) {
      return;
    }
    view.dispatch({
      effects: setRemoteCursorsEffect.of(remotePeers),
    });
  }, [remotePeers]);

  return <div ref={containerRef} className="editor-pane" />;
});
