import { Annotation, Prec } from "@codemirror/state";
import { EditorView, keymap } from "@codemirror/view";
import { basicSetup } from "codemirror";
import { defaultKeymap } from "@codemirror/commands";
import { loadPieces, PlainText } from "./pieces";

const remoteAnnotation = Annotation.define<boolean>();

interface Port {
  id: number;
  crdt: PlainText;
  view: EditorView;
  flush(syncAfter?: boolean): void;
}

const ports: Port[] = [];

function replaceEditorText(port: Port, cursor: number): void {
  const text = port.crdt.toString();
  if (text === port.view.state.doc.toString()) return;
  port.view.dispatch({
    changes: { from: 0, to: port.view.state.doc.length, insert: text },
    selection: { anchor: Math.min(cursor, text.length) },
    annotations: [remoteAnnotation.of(true)],
  });
}

function synchronize(source: Port): void {
  for (const target of ports) {
    if (target === source) continue;
    target.flush(false);

    const targetCursor = target.crdt.syncFrom(
      source.crdt,
      target.view.state.selection.main.head,
    );
    replaceEditorText(target, targetCursor);

    const sourceCursor = source.crdt.syncFrom(
      target.crdt,
      source.view.state.selection.main.head,
    );
    replaceEditorText(source, sourceCursor);
  }
}

function createEditor(parent: HTMLElement, module: Awaited<ReturnType<typeof loadPieces>>): Port {
  const crdt = new PlainText(module);
  const editorId = ports.length + 1;
  if (editorId === 1) crdt.insert(0, `Hello CRDT! Editor ${editorId}`);

  let pendingInsert: { from: number; text: string } | null = null;
  let debounceTimer: number | null = null;
  let port: Port;

  const flush = (syncAfter = true): void => {
    if (debounceTimer !== null) {
      clearTimeout(debounceTimer);
      debounceTimer = null;
    }
    if (pendingInsert === null) return;
    crdt.insert(pendingInsert.from, pendingInsert.text);
    pendingInsert = null;
    if (syncAfter) synchronize(port);
  };

  const updateListener = EditorView.updateListener.of((update) => {
    if (update.transactions.some((transaction) => transaction.annotation(remoteAnnotation))) return;
    if (!update.docChanged) return;

    let needsSync = false;
    update.changes.iterChanges((fromA, toA, _fromB, _toB, inserted) => {
      if (toA > fromA) {
        flush(false);
        crdt.delete(fromA, toA);
        needsSync = true;
      }

      const text = inserted.toString();
      if (text.length === 0) return;
      if (pendingInsert && fromA === pendingInsert.from + pendingInsert.text.length) {
        pendingInsert.text += text;
      } else {
        flush(false);
        pendingInsert = { from: fromA, text };
      }
      if (debounceTimer !== null) clearTimeout(debounceTimer);
      debounceTimer = window.setTimeout(() => flush(), 250);
    });

    if (needsSync) synchronize(port);
  });

  const refresh = (): void => {
    replaceEditorText(port, port.view.state.selection.main.head);
    synchronize(port);
  };

  const customKeymap = keymap.of([
    {
      key: "Mod-z",
      run: () => {
        flush(false);
        crdt.undo();
        refresh();
        return true;
      },
    },
    {
      key: "Mod-y",
      run: () => {
        flush(false);
        crdt.redo();
        refresh();
        return true;
      },
    },
    {
      key: "Mod-Shift-z",
      run: () => {
        flush(false);
        crdt.redo();
        refresh();
        return true;
      },
    },
    ...defaultKeymap,
  ]);

  const preventBrowserUndo = EditorView.domEventHandlers({
    beforeinput(event) {
      if (event.inputType === "historyUndo" || event.inputType === "historyRedo") {
        event.preventDefault();
        return true;
      }
      return false;
    },
  });

  const view = new EditorView({
    doc: crdt.toString(),
    extensions: [preventBrowserUndo, Prec.highest(customKeymap), basicSetup, updateListener],
    parent,
  });

  port = { id: editorId, crdt, view, flush };
  ports.push(port);
  if (editorId !== 1) synchronize(port);
  return port;
}

async function init(): Promise<void> {
  const status = document.getElementById("status")!;
  const editors = document.getElementById("editors-container")!;
  const addEditor = document.getElementById("add-editor-btn")!;

  try {
    const module = await loadPieces();
    status.innerText = "Rust WASM loaded";
    const firstEditor = document.getElementById("editor-1");
    if (firstEditor) createEditor(firstEditor, module);

    addEditor.addEventListener("click", () => {
      const element = document.createElement("div");
      element.className = "editor-wrapper";
      editors.appendChild(element);
      createEditor(element, module);
    });
  } catch (error) {
    status.innerText = "Failed to load Rust WASM";
    throw error;
  }
}

void init();
