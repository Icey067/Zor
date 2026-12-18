import { useEffect, useImperativeHandle, useRef, forwardRef } from 'react';
import { EditorState } from '@codemirror/state';
import { EditorView, keymap, lineNumbers, highlightActiveLine } from '@codemirror/view';
import { defaultKeymap, history, historyKeymap } from '@codemirror/commands';
import { markdown } from '@codemirror/lang-markdown';
import { oneDark } from '@codemirror/theme-one-dark';
import {
  applyRemoteTextToView,
  setViewText,
  updateRemoteCursors,
  zorvCollab,
  type LocalTextChange,
  type RemotePeerCursor,
} from '@zorv/codemirror';

export type { LocalTextChange, RemotePeerCursor };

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
        if (viewRef.current) {
          applyRemoteTextToView(viewRef.current, nextText);
        }
      },
      setInitialText(text: string) {
        if (viewRef.current) {
          setViewText(viewRef.current, text);
        }
      },
    }),
    [],
  );

  useEffect(() => {
    const container = containerRef.current;
    if (!container) {
      return;
    }

    const collab = zorvCollab(
      {
        applyLocalChanges(changes) {
          onLocalChangesRef.current(changes);
        },
      },
      {
        setLocalCursor(offset) {
          onCursorChangeRef.current(offset);
        },
      },
    );

    const state = EditorState.create({
      doc: initialText,
      extensions: [
        lineNumbers(),
        highlightActiveLine(),
        history(),
        keymap.of([...defaultKeymap, ...historyKeymap]),
        markdown(),
        oneDark,
        collab,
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
    if (viewRef.current) {
      updateRemoteCursors(viewRef.current, remotePeers);
    }
  }, [remotePeers]);

  return <div ref={containerRef} className="editor-pane" />;
});
