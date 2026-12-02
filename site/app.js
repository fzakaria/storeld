// The playground: boot the Xnix monitor and a closure on the small RV64
// machine (emu.wasm), and show every crossing between store paths.
//
// The page never decides what is allowed. The monitor does, inside the
// machine. The page watches user mode trap and resume, and works out
// from the instruction and the two program counters what just happened.

// The machine's memory map. See emu/rv64.h and monitor/layout.h.
const RAM_SIZE = 0x01000000;
const CLOSURE_OFFSET = 0x00800000;
const PAGE_SIZE = 4096;

// How many instructions emu_run may execute per call, and how many
// calls a single step may take before the page gives up on the machine.
const BUDGET = 2_000_000n;
const MAX_BUDGETS = 200;

// enum emu_event.
const Emu = Object.freeze({ BUDGET: 0, TRAP: 1, RESUME: 2, HALT: 3 });

// Byte offsets of the fields of struct emu_report.
const Report = Object.freeze({
  cause: 0,
  pc: 8,
  tval: 16,
  insn: 24,
  exitCode: 28,
  resumePc: 32,
  resumeA0: 40,
});

// Instruction encodings. See include/xnix/encoding.h.
const Insn = Object.freeze({
  XCALL: { match: 0x0000000b, mask: 0x00000fff },
  XTAIL: { match: 0x0000008b, mask: 0x00000fff },
  XRET: { match: 0x0000002b, mask: 0xffffffff },
  XLEND: { match: 0x0000102b, mask: 0xfe007fff },
  XLENDW: { match: 0x0200102b, mask: 0xfe007fff },
  XCHECK: { match: 0x0000202b, mask: 0xfe007fff },
  XCHECKW: { match: 0x0200202b, mask: 0xfe007fff },
});

// mcause of a trap on an instruction the core does not know, which is
// how every Xnix instruction reaches the monitor. See monitor/riscv.h.
const CAUSE_ILLEGAL_INSTRUCTION = 2;
const IMPORT_SHIFT = 12;
const RS1_SHIFT = 15;
const RS2_SHIFT = 20;
const REG_MASK = 0x1f;
const REG_BYTES = 8;
const REG_RA = 1;
const INSN_SIZE = 4;

// The mnemonics the extension adds, for colouring the disassembly.
const XNIX_MNEMONICS = new Set([
  "xcall",
  "xtail",
  "xret",
  "xlend",
  "xlendw",
  "xcheck",
  "xcheckw",
  "xentry",
  "xshare",
]);

// Crossings that are part of the call around them, and not worth a stop of their own.
const FOLDED_KINDS = new Set(["lend", "check", "syscall", "unshare"]);

// Pacing of an animated run, in milliseconds per crossing.
const STEP_MS = 80;
const DENIED_MS = 1300;

// The length of the hash prefix shown next to a store path.
const HASH_PREFIX = 12;
const STORE_PREFIX = /^\/nix\/store\/[a-z0-9]+-/;

// Geometry of the closure graph, in SVG user units.
const Graph = Object.freeze({
  width: 360,
  nodeWidth: 124,
  nodeHeight: 38,
  layerGap: 64,
  top: 12,
  // Long edges run down lanes on the left, clear of the nodes.
  laneLeft: 10,
  laneGap: 12,
  nodesLeft: 62,
});

const SVG_NS = "http://www.w3.org/2000/svg";

function matches(insn, encoding) {
  return (insn & encoding.mask) >>> 0 === encoding.match >>> 0;
}

function shortName(path) {
  return path.replace(STORE_PREFIX, "");
}

function hex(value, digits = 8) {
  return "0x" + value.toString(16).padStart(digits, "0");
}

function element(tag, className, text) {
  const node = document.createElement(tag);
  if (className) {
    node.className = className;
  }
  if (text !== undefined) {
    node.textContent = text;
  }
  return node;
}

// Scroll container so that row is in view, without scrolling the page.
// The container is positioned, so offsetTop counts from the container.
function reveal(container, row) {
  const top = row.offsetTop;
  const visible =
    top >= container.scrollTop &&
    top + row.offsetHeight <= container.scrollTop + container.clientHeight;
  if (!visible) {
    container.scrollTop = top - container.clientHeight / 2;
  }
}

function svg(tag, attributes = {}) {
  const node = document.createElementNS(SVG_NS, tag);
  for (const [name, value] of Object.entries(attributes)) {
    node.setAttribute(name, value);
  }
  return node;
}

// The small RV64 machine.
class Machine {
  static async create() {
    const machine = new Machine();
    const bytes = await (await fetch("emu.wasm")).arrayBuffer();
    const { instance } = await WebAssembly.instantiate(bytes, {
      env: { emu_host_putchar: (c) => machine.onChar(String.fromCharCode(c)) },
    });
    machine.exports = instance.exports;
    return machine;
  }

  constructor() {
    // Replaced by whoever wants the console output.
    this.onChar = () => {};
  }

  // Load a monitor and a closure into RAM and reset the processor.
  boot(monitor, closure) {
    const ram = new Uint8Array(this.exports.memory.buffer, this.exports.emu_ram(), RAM_SIZE);
    ram.fill(0);
    ram.set(monitor, 0);
    ram.set(closure, CLOSURE_OFFSET);
    this.exports.emu_reset();
  }

  // Run until user mode traps, user mode resumes, or the machine halts.
  next() {
    for (let i = 0; i < MAX_BUDGETS; i++) {
      const event = this.exports.emu_run(BUDGET);
      if (event === Emu.BUDGET) {
        continue;
      }

      const view = new DataView(this.exports.memory.buffer, this.exports.emu_last_report());
      const field = (offset) => Number(view.getBigUint64(offset, true));
      return {
        event,
        cause: field(Report.cause),
        pc: field(Report.pc),
        tval: field(Report.tval),
        insn: view.getUint32(Report.insn, true),
        exitCode: view.getUint32(Report.exitCode, true),
        resumePc: field(Report.resumePc),
        resumeA0: field(Report.resumeA0),
      };
    }
    throw new Error("the machine neither trapped nor halted");
  }

  reg(index) {
    const view = new DataView(this.exports.memory.buffer, this.exports.emu_regs());
    return Number(view.getBigUint64(index * REG_BYTES, true));
  }
}

// One boot of one scenario: the machine, plus a mirror of who is
// running and who called whom, rebuilt from what the machine reports.
class Session {
  constructor(machine, scenario, monitor, closure) {
    this.machine = machine;
    this.scenario = scenario;
    this.console = "";
    this.stack = [];
    // The store path whose shared code the top of the stack is running, if any.
    this.shared = null;
    this.finished = false;
    this.pendingTrap = null;
    this.bases = new Map();

    machine.onChar = (char) => {
      this.console += char;
    };
    machine.boot(monitor, closure);
  }

  // The monitor lists each store path with the address it was loaded
  // at. Read the addresses off the console.
  readBases() {
    const line = /^ {6}[0-9a-f]{12} {2}0x([0-9a-f]{8}) {2}(\S+)$/gm;
    for (const match of this.console.matchAll(line)) {
      this.bases.set(match[2], parseInt(match[1], 16));
    }
  }

  // The store path whose image contains addr.
  owner(addr) {
    for (const path of this.scenario.storePaths) {
      const base = this.bases.get(path.path);
      if (base === undefined) {
        continue;
      }
      const span = Math.ceil(path.memSize / PAGE_SIZE) * PAGE_SIZE;
      if (addr >= base && addr < base + span) {
        return path;
      }
    }
    return null;
  }

  byHash(hash) {
    return this.scenario.storePaths.find((path) => path.sha256 === hash) ?? null;
  }

  // The offset of an address in the image of the store path that owns it.
  offsetOf(path, addr) {
    return addr - this.bases.get(path.path);
  }

  // Advance to the next crossing. Returns null once the machine is off.
  step() {
    while (!this.finished) {
      const report = this.machine.next();

      if (report.event === Emu.HALT) {
        this.finished = true;
        return this.halted(report);
      }

      if (report.event === Emu.TRAP) {
        // Remember the trap, and the registers before the monitor touches them.
        const insn = report.insn >>> 0;
        this.pendingTrap = {
          ...report,
          insn,
          rs1: this.machine.reg((insn >>> RS1_SHIFT) & REG_MASK),
          rs2: this.machine.reg((insn >>> RS2_SHIFT) & REG_MASK),
          ra: this.machine.reg(REG_RA),
          consoleMark: this.console.length,
        };
        continue;
      }

      // The first return to user mode is the root starting.
      if (this.pendingTrap === null) {
        this.readBases();
        const root = this.owner(report.resumePc);
        this.stack = [root];
        return { kind: "boot", to: root };
      }

      const trap = this.pendingTrap;
      this.pendingTrap = null;

      // Not every trap is a crossing: a stack that grew is nobody's business.
      const event = this.classify(trap, report);
      if (event !== null) {
        return event;
      }
    }
    return null;
  }

  // Who trapped, and at which of their instructions. A jump into another
  // store path traps at its target, so the trapping pc belongs to the
  // victim. The store path to blame is the one that was running, and the
  // instruction is the jump, which is the one before the return address.
  //
  // Shared code is the exception: its instructions belong to another
  // store path, and the store path that called it is still the one running.
  blame(trap) {
    const running = this.stack.at(-1);
    const image = this.owner(trap.pc);
    if (image === running) {
      return { from: running, pc: trap.pc };
    }
    if (this.shared !== null && image === this.shared) {
      return { from: running, image, pc: trap.pc };
    }
    const jump = trap.ra - INSN_SIZE;
    return { from: running, pc: this.owner(jump) === running ? jump : undefined };
  }

  // What a trap out of user mode and the return from it amounted to.
  classify(trap, resume) {
    // image is the store path the instruction is in, when that is not from.
    const { from, image, pc } = this.blame(trap);
    const to = this.owner(resume.resumePc);
    const said = this.console.slice(trap.consoleMark);
    const base = { from, image, pc, depth: this.stack.length };
    const isCheck = matches(trap.insn, Insn.XCHECK) || matches(trap.insn, Insn.XCHECKW);

    // The monitor says so when it refuses something.
    if (said.includes("xnix: DENIED")) {
      const denied = {
        ...base,
        kind: "denied",
        to,
        what: said.match(/xnix: DENIED (.*)/)[1],
        victim: this.owner(trap.tval),
      };

      // A pointer that was not lent is the doing of whoever passed the
      // pointer: the caller of the store path that checked.
      if (isCheck && this.stack.length > 1) {
        denied.from = this.stack.at(-2);
        denied.image = from;
      }

      // A shared call ends without anyone leaving the stack.
      if (this.shared !== null) {
        this.shared = null;
      } else {
        this.stack.pop();
      }
      return denied;
    }

    // A trap that is not an Xnix instruction, and was not refused, is the stack growing.
    if (trap.cause !== CAUSE_ILLEGAL_INSTRUCTION) {
      return null;
    }

    if (matches(trap.insn, Insn.XCALL) || matches(trap.insn, Insn.XTAIL)) {
      const index = trap.insn >>> IMPORT_SHIFT;
      const imported = from.imports[index];
      const callee = this.byHash(from.refs[imported.slot].sha256);

      // An import of the kernel is a system call, and the caller keeps running.
      if (callee.kind === "kernel") {
        return { ...base, kind: "syscall", to: callee, symbol: imported.name, said };
      }

      // Shared code runs as its caller, so nobody new is running.
      if (imported.shared) {
        this.shared = callee;
        return { ...base, kind: "share", to: callee, symbol: imported.name, index };
      }

      this.stack.push(callee);
      return { ...base, kind: "call", to: callee, symbol: imported.name, index };
    }

    if (matches(trap.insn, Insn.XRET)) {
      if (this.shared !== null) {
        const lender = this.shared;
        this.shared = null;
        return { ...base, kind: "unshare", to: from, lender };
      }
      this.stack.pop();
      return { ...base, kind: "return", to };
    }

    if (isCheck) {
      const writable = matches(trap.insn, Insn.XCHECKW);
      return { ...base, kind: "check", to: from, addr: trap.rs1, length: trap.rs2, writable };
    }

    const writable = matches(trap.insn, Insn.XLENDW);
    return { ...base, kind: "lend", to: from, addr: trap.rs1, length: trap.rs2, writable };
  }

  // What the machine powering off amounted to.
  halted(report) {
    const trap = this.pendingTrap;
    this.pendingTrap = null;

    // The monitor refused the closure before any store path ran.
    if (trap === null) {
      const culprit = this.console.match(/^ {6}\((\S+)\)$/m);
      return { kind: "refused", depth: 0, broken: culprit ? culprit[1] : null };
    }

    const { from, image, pc } = this.blame(trap);
    const said = this.console.slice(trap.consoleMark);
    if (said.includes("xnix: DENIED")) {
      return {
        kind: "denied",
        from,
        image,
        pc,
        depth: this.stack.length,
        to: null,
        what: said.match(/xnix: DENIED (.*)/)[1],
        victim: this.owner(trap.tval),
      };
    }
    return { kind: "exit", from, pc, depth: 0, code: report.exitCode };
  }
}

// The closure as a layered drawing: the root on top, each store path
// below everything that references it.
class GraphView {
  constructor(root, onSelect) {
    this.root = root;
    this.onSelect = onSelect;
  }

  render(scenario) {
    this.root.replaceChildren();
    this.nodes = new Map();
    this.edges = new Map();
    this.denials = new Map();

    const paths = scenario.storePaths;
    const byHash = new Map(paths.map((path) => [path.sha256, path]));
    const refsOf = (path) => path.refs.map((ref) => byHash.get(ref.sha256)).filter(Boolean);

    // A store path's layer is the longest chain of references that reaches it.
    const layer = new Map();
    const place = (path, depth) => {
      if ((layer.get(path) ?? -1) >= depth) {
        return;
      }
      layer.set(path, depth);
      refsOf(path).forEach((ref) => place(ref, depth + 1));
    };
    place(paths[0], 0);

    const layers = [];
    for (const path of paths) {
      (layers[layer.get(path)] ??= []).push(path);
    }

    // Lay each layer out left to right, in the space to the right of the lanes.
    const position = new Map();
    const usable = Graph.width - Graph.nodesLeft;
    layers.forEach((members, depth) => {
      members.forEach((path, index) => {
        const x = Graph.nodesLeft + (usable * (index + 0.5)) / members.length;
        const y = Graph.top + depth * Graph.layerGap + Graph.nodeHeight / 2;
        position.set(path, { x: members.length === 1 ? Graph.nodesLeft + usable * 0.36 : x, y });
      });
    });

    const height = Graph.top * 2 + (layers.length - 1) * Graph.layerGap + Graph.nodeHeight;
    this.root.setAttribute("viewBox", `0 0 ${Graph.width} ${height}`);

    const edgeLayer = svg("g");
    const nodeLayer = svg("g");
    this.attemptLayer = svg("g");
    this.root.append(edgeLayer, nodeLayer, this.attemptLayer);

    // Edges between neighbouring layers are straight. Longer ones take a lane.
    let lane = 0;
    for (const path of paths) {
      for (const ref of refsOf(path)) {
        const a = position.get(path);
        const b = position.get(ref);
        const half = Graph.nodeHeight / 2;
        let d;
        if (layer.get(ref) - layer.get(path) === 1) {
          d = `M${a.x},${a.y + half} L${b.x},${b.y - half - 5}`;
        } else {
          const x = Graph.laneLeft + lane * Graph.laneGap;
          const left = Graph.nodeWidth / 2;
          lane++;
          d = `M${a.x - left},${a.y} C${x},${a.y} ${x},${b.y} ${b.x - left - 6},${b.y}`;
        }
        const edge = svg("path", { class: "edge", d, "marker-end": "url(#arrow)" });
        edgeLayer.append(edge);
        this.edges.set(`${path.path}>${ref.path}`, edge);
      }
    }

    // The arrowhead every edge ends in.
    const marker = svg("marker", {
      id: "arrow",
      viewBox: "0 0 10 10",
      refX: 5,
      refY: 5,
      markerWidth: 6,
      markerHeight: 6,
      orient: "auto-start-reverse",
    });
    marker.append(svg("path", { d: "M0,0 L10,5 L0,10 z", class: "arrow" }));
    const defs = svg("defs");
    defs.append(marker);
    this.root.prepend(defs);

    for (const path of paths) {
      const { x, y } = position.get(path);
      const group = svg("g", { class: "node", tabindex: 0 });
      group.append(
        svg("rect", {
          x: x - Graph.nodeWidth / 2,
          y: y - Graph.nodeHeight / 2,
          width: Graph.nodeWidth,
          height: Graph.nodeHeight,
          rx: 5,
        }),
      );

      const label = svg("text", { x, y: y - 2, "text-anchor": "middle" });
      label.textContent = shortName(path.path);
      const sub = svg("text", { x, y: y + 11, "text-anchor": "middle", class: "sub" });
      sub.textContent = path.sha256.slice(0, HASH_PREFIX);
      const badge = svg("text", {
        x: x + Graph.nodeWidth / 2 + 4,
        y: y - Graph.nodeHeight / 2 + 9,
        class: "badge",
      });
      group.append(label, sub, badge);

      group.addEventListener("click", () => this.onSelect(path));
      nodeLayer.append(group);
      this.nodes.set(path.path, { group, badge, x, y });
    }
  }

  // Show who is running and who is waiting on them.
  setStack(stack) {
    const running = stack.at(-1);
    for (const [path, { group }] of this.nodes) {
      group.classList.toggle("current", running?.path === path);
      group.classList.toggle(
        "on-stack",
        stack.some((entry) => entry?.path === path),
      );
    }

    const chain = new Set();
    for (let i = 1; i < stack.length; i++) {
      chain.add(`${stack[i - 1].path}>${stack[i].path}`);
    }
    for (const [key, edge] of this.edges) {
      edge.classList.toggle("on-stack", chain.has(key));
      edge.classList.remove("flash");
    }
    this.attemptLayer.replaceChildren();
    for (const { group } of this.nodes.values()) {
      group.classList.remove("denied");
    }
  }

  flash(from, to) {
    const edge =
      this.edges.get(`${from.path}>${to.path}`) ?? this.edges.get(`${to.path}>${from.path}`);
    edge?.classList.add("flash");
  }

  // Add one to the number of refused attempts shown beside the offender.
  countDenial(offender) {
    const count = (this.denials.get(offender.path) ?? 0) + 1;
    this.denials.set(offender.path, count);
    this.nodes.get(offender.path).badge.textContent = `✕${count}`;
  }

  // Draw a refused attempt: the offender in red, and a dashed line to the victim.
  deny(offender, victim) {
    const node = this.nodes.get(offender.path);
    node.group.classList.add("denied");

    const target = victim ? this.nodes.get(victim.path) : null;
    if (target && target !== node) {
      this.attemptLayer.append(
        svg("line", { class: "attempt", x1: node.x, y1: node.y, x2: target.x, y2: target.y }),
      );
    }
  }

  markBroken(path) {
    this.nodes.get(path)?.group.classList.add("broken");
  }
}

// The source and the disassembly of one store path, side by side.
class CodeView {
  constructor() {
    this.tabs = document.getElementById("path-tabs");
    this.fileTabs = document.getElementById("file-tabs");
    this.pathLine = document.getElementById("path-line");
    this.source = document.getElementById("source");
    this.asm = document.getElementById("asm");
    this.tables = document.getElementById("tables");
    this.path = null;
    this.file = null;
  }

  render(scenario) {
    this.scenario = scenario;
    this.tabs.replaceChildren();
    for (const path of scenario.storePaths) {
      const tab = element("button", "", shortName(path.path));
      tab.type = "button";
      tab.addEventListener("click", () => this.show(path));
      tab.dataset.path = path.path;
      this.tabs.append(tab);
    }
    this.show(scenario.storePaths[0]);
  }

  show(path) {
    if (this.path === path) {
      return;
    }
    this.path = path;
    for (const tab of this.tabs.children) {
      tab.setAttribute("aria-selected", String(tab.dataset.path === path.path));
    }
    this.pathLine.textContent = `${path.path}  sha256:${path.sha256}`;

    this.renderAsm(path);
    this.renderTables(path);

    this.fileTabs.replaceChildren();
    for (const file of path.sources) {
      const tab = element("button", "", file.name);
      tab.type = "button";
      tab.dataset.file = file.name;
      tab.addEventListener("click", () => this.showFile(file));
      this.fileTabs.append(tab);
    }
    if (path.sources.length > 0) {
      this.showFile(path.sources[0]);
    } else {
      this.file = null;
      this.source.replaceChildren(
        element("span", "row comment", "No code. The kernel's image is a header: its exports are"),
        element("span", "row comment", "system call numbers, and the monitor does the rest."),
      );
    }
  }

  showFile(file) {
    this.file = file;
    for (const tab of this.fileTabs.children) {
      tab.setAttribute("aria-selected", String(tab.dataset.file === file.name));
    }

    // One row per line. A block comment can span rows, so carry the state.
    this.source.replaceChildren();
    let inComment = false;
    file.text
      .replace(/\n$/, "")
      .split("\n")
      .forEach((text, index) => {
        const row = element("span", "row");
        row.dataset.line = index + 1;
        row.append(element("span", "number", String(index + 1).padStart(3) + "  "));

        const starts = inComment || text.trimStart().startsWith("/*");
        const body = element("span", starts ? "comment" : "", text);
        inComment = starts && !text.includes("*/");
        row.append(body);

        row.addEventListener("mouseenter", () => this.link(file.name, index + 1));
        row.addEventListener("mouseleave", () => this.link(null, null));
        this.source.append(row);
      });
  }

  // What an Xnix instruction means in this store path, as a note beside it.
  note(path, instruction) {
    const byHash = (hash) => this.scenario.storePaths.find((other) => other.sha256 === hash);

    switch (instruction.mnemonic) {
      case "xcall":
      case "xtail": {
        const imported = path.imports[Number(instruction.operands)];
        if (!imported) {
          return "no such import: this traps";
        }
        const callee = byHash(path.refs[imported.slot].sha256);
        return `${imported.name} in ${shortName(callee.path)}`;
      }
      case "xentry":
        return "other store paths may land here";
      case "xshare":
        return "other store paths may run this as themselves";
      case "xcheck":
        return "stop unless the caller lent this";
      case "xcheckw":
        return "stop unless the caller lent this, writable";
      case "xret":
        return "back to the caller";
      case "xlend":
        return "lend, read-only";
      case "xlendw":
        return "lend, writable";
      default:
        return null;
    }
  }

  renderAsm(path) {
    this.asm.replaceChildren();
    if (path.asm.length === 0) {
      this.asm.append(element("span", "row comment", "Nothing to disassemble."));
      return;
    }

    let symbol = null;
    for (const instruction of path.asm) {
      if (instruction.symbol !== symbol) {
        symbol = instruction.symbol;
        this.asm.append(element("span", "symbol", `<${symbol}>:`));
      }

      const row = element("span", "row");
      row.dataset.addr = instruction.addr;
      if (instruction.file) {
        row.dataset.file = instruction.file;
        row.dataset.line = instruction.line;
      }

      const isXnix = XNIX_MNEMONICS.has(instruction.mnemonic);
      row.append(
        element("span", "addr", instruction.addr.toString(16).padStart(4) + "  "),
        element("span", "bytes", instruction.bytes + "  "),
        element("span", isXnix ? "xnix" : "", instruction.mnemonic.padEnd(7)),
        element("span", isXnix ? "xnix" : "", instruction.operands),
      );
      const note = this.note(path, instruction);
      if (note) {
        row.append(element("span", "note", `   # ${note}`));
      }

      row.addEventListener("mouseenter", () => this.link(instruction.file, instruction.line));
      row.addEventListener("mouseleave", () => this.link(null, null));
      this.asm.append(row);
    }
  }

  // Highlight a source line together with the instructions compiled from it.
  link(file, line) {
    for (const row of this.asm.querySelectorAll(".row")) {
      row.classList.toggle(
        "linked",
        file !== null && row.dataset.file === file && Number(row.dataset.line) === line,
      );
    }
    for (const row of this.source.querySelectorAll(".row")) {
      row.classList.toggle(
        "linked",
        file !== null && this.file?.name === file && Number(row.dataset.line) === line,
      );
    }
  }

  // The three tables of the image header.
  renderTables(path) {
    const column = (title, items, empty) => {
      const box = element("div");
      box.append(element("h4", "", title));
      const list = element("ol");
      if (items.length === 0) {
        list.append(element("li", "none", empty));
      }
      items.forEach(([index, text]) => {
        const item = element("li");
        item.append(element("span", "index", index), document.createTextNode(text));
        item.title = text;
        list.append(item);
      });
      box.append(list);
      return box;
    };

    const refs = path.refs.map((ref, slot) => [
      String(slot),
      `${ref.sha256.slice(0, HASH_PREFIX)} ${shortName(ref.path)}`,
    ]);
    const shared = (item) => (item.shared ? " (shared)" : "");
    const imports = path.imports.map((imported, index) => [
      String(index),
      `${imported.name} = slot ${imported.slot} + ${hex(imported.offset, 1)}${shared(imported)}`,
    ]);
    const exports = path.exports.map((exported) => [
      "",
      `${exported.name} @ ${hex(exported.offset, 1)}${shared(exported)}`,
    ]);

    this.tables.replaceChildren(
      column("References (slots)", refs, "references nothing"),
      column("Imports (xcall operands)", imports, "imports nothing"),
      column("Exports (xentry, xshare)", exports, "exports nothing"),
    );
  }

  // Show the instruction a crossing happened at.
  highlight(event, session) {
    for (const row of this.asm.querySelectorAll(".hit, .hit-deny")) {
      row.classList.remove("hit", "hit-deny");
    }
    if (!event.from || event.pc === undefined) {
      return;
    }

    // The instruction is in the running store path, unless the code was shared.
    const where = event.image ?? event.from;
    this.show(where);
    const offset = session.offsetOf(where, event.pc);
    const row = this.asm.querySelector(`.row[data-addr="${offset}"]`);
    if (!row) {
      return;
    }
    row.classList.add(event.kind === "denied" ? "hit-deny" : "hit");
    reveal(this.asm, row);

    // Bring the source line along when the instruction has one in a file on show.
    const file = this.path.sources.find((source) => source.name === row.dataset.file);
    if (file) {
      this.showFile(file);
      this.link(file.name, Number(row.dataset.line));
      const line = this.source.querySelector(`.row[data-line="${row.dataset.line}"]`);
      if (line) {
        reveal(this.source, line);
      }
    }
  }
}

// The console, coloured by who is speaking.
function renderConsole(node, text) {
  node.replaceChildren();
  let inDenial = false;
  for (const line of text.split("\n")) {
    let kind = "";
    if (line.startsWith("xnix: DENIED") || line.startsWith("xnix: REFUSED")) {
      inDenial = true;
    } else if (!line.startsWith("      ")) {
      inDenial = false;
    }

    if (inDenial) {
      kind = "deny";
    } else if (line.startsWith("kernel: exec")) {
      kind = "danger";
    } else if (line.startsWith("xnix:") || line.startsWith("      ")) {
      kind = "monitor";
    }
    node.append(element("span", kind, line + "\n"));
  }
  node.scrollTop = node.scrollHeight;
}

// One line of the crossings list.
function describe(event) {
  const indent = "  ".repeat(Math.max(0, event.depth - 1));
  const from = event.from ? shortName(event.from.path) : "";
  const to = event.to ? shortName(event.to.path) : "";

  switch (event.kind) {
    case "boot":
      return { glyph: "▶", text: `start ${to}` };
    case "call":
      return { glyph: "→", text: `${indent}${from} calls ${event.symbol} in ${to}` };
    case "return":
      return { glyph: "←", text: `${indent}back in ${to}`, className: "muted" };
    case "share":
      return { glyph: "↻", text: `${indent}${from} runs ${event.symbol} from ${to}, as itself` };
    case "unshare":
      return {
        glyph: "←",
        text: `${indent}${from} is done with code from ${shortName(event.lender.path)}`,
        className: "muted",
      };
    case "check": {
      const mode = event.writable ? "writable" : "read-only";
      return {
        glyph: "·",
        text: `${indent}${from} checks ${event.length} bytes were lent, ${mode}`,
        className: "muted",
      };
    }
    case "syscall": {
      const dangerous = event.symbol === "sys_exec";
      return {
        glyph: "◆",
        text: `${indent}${from}: ${event.symbol}`,
        className: dangerous ? "danger" : "muted",
      };
    }
    case "lend": {
      const mode = event.writable ? "writable" : "read-only";
      return {
        glyph: "·",
        text: `${indent}${from} lends ${event.length} bytes, ${mode}`,
        className: "muted",
      };
    }
    case "denied":
      return { glyph: "✕", text: `${indent}${from}: ${event.what}`, className: "denied" };
    case "refused":
      return { glyph: "✕", text: "closure refused: a hash does not match", className: "denied" };
    case "exit":
      return { glyph: "■", text: `root returned ${event.code}` };
    default:
      return { glyph: "?", text: event.kind };
  }
}

// The page: one scenario at a time, stepped by hand or on a timer.
class Playground {
  constructor(data, machine, monitor) {
    this.data = data;
    this.machine = machine;
    this.monitor = monitor;
    this.closures = new Map();
    this.timer = null;

    this.eventList = document.getElementById("events");
    this.eventCount = document.getElementById("event-count");
    this.consoleNode = document.getElementById("console");
    this.status = document.getElementById("status");
    this.stackLine = document.getElementById("stack");
    this.summary = document.getElementById("scenario-summary");
    this.runButton = document.getElementById("run");
    this.stepButton = document.getElementById("step");
    this.finishButton = document.getElementById("finish");

    this.code = new CodeView();
    this.graph = new GraphView(document.getElementById("graph"), (path) => this.code.show(path));

    this.runButton.addEventListener("click", () => this.toggleRun());
    this.stepButton.addEventListener("click", () => this.stepOnce());
    this.finishButton.addEventListener("click", () => this.finish());
    document.getElementById("reset").addEventListener("click", () => this.select(this.scenario));

    // One button per scenario.
    const picker = document.getElementById("scenarios");
    for (const scenario of data.scenarios) {
      const button = element("button", "", scenario.title);
      button.type = "button";
      button.setAttribute("role", "tab");
      button.dataset.id = scenario.id;
      button.addEventListener("click", () => this.select(scenario));
      picker.append(button);
    }
  }

  async closure(scenario) {
    if (!this.closures.has(scenario.id)) {
      const bytes = new Uint8Array(await (await fetch(scenario.closure)).arrayBuffer());
      this.closures.set(scenario.id, bytes);
    }
    return this.closures.get(scenario.id);
  }

  // Load a scenario and leave the machine at its first instruction.
  async select(scenario) {
    this.stop();
    this.scenario = scenario;
    for (const button of document.getElementById("scenarios").children) {
      button.setAttribute("aria-selected", String(button.dataset.id === scenario.id));
    }
    this.summary.textContent = scenario.summary;

    this.session = new Session(this.machine, scenario, this.monitor, await this.closure(scenario));
    this.events = [];
    this.denied = 0;
    this.owned = false;

    this.eventList.replaceChildren();
    this.eventCount.textContent = "";
    this.graph.render(scenario);
    this.code.render(scenario);
    renderConsole(this.consoleNode, "");
    this.stackLine.textContent = "Not started. Run boots the machine.";
    this.setStatus("", "");
    this.setButtons();
  }

  setButtons() {
    const done = this.session.finished;
    this.runButton.disabled = done;
    this.stepButton.disabled = done;
    this.finishButton.disabled = done;
    this.runButton.textContent = this.timer === null ? "Run" : "Pause";
  }

  setStatus(text, kind) {
    this.status.textContent = text;
    this.status.className = `status ${kind}`;
  }

  // Take crossings until one worth looking at. Returns that crossing, or null at the end.
  advance() {
    for (;;) {
      const event = this.session.step();
      if (event === null) {
        return null;
      }
      this.record(event);

      // Lends, checks and system calls are part of the call around them.
      if (!FOLDED_KINDS.has(event.kind)) {
        return event;
      }
    }
  }

  record(event) {
    this.events.push(event);
    if (event.kind === "denied" || event.kind === "refused") {
      this.denied++;
    }
    if (event.kind === "denied") {
      this.graph.countDenial(event.from);
    }
    if (event.kind === "syscall" && event.symbol === "sys_exec") {
      this.owned = true;
    }

    const { glyph, text, className } = describe(event);
    const item = element("li", className ?? "");
    item.append(element("span", "glyph", glyph), document.createTextNode(text));
    item.title = text.trim();
    item.addEventListener("click", () => this.inspect(event, item));
    this.eventList.append(item);
    event.item = item;
  }

  // Bring every view up to date with the last crossing.
  show(event) {
    const stack = this.session.stack.filter(Boolean);
    this.graph.setStack(this.session.finished ? [] : stack);

    if (event.kind === "call" || event.kind === "return" || event.kind === "share") {
      this.graph.flash(event.from, event.to);
    }
    if (event.kind === "denied") {
      this.graph.deny(event.from, event.victim);
    }
    if (event.kind === "refused" && event.broken) {
      this.graph.markBroken(event.broken);
    }

    this.stackLine.replaceChildren();
    if (stack.length > 0 && !this.session.finished) {
      this.stackLine.append("running: ");
      stack.forEach((path, index) => {
        const name = shortName(path.path);
        this.stackLine.append(index === stack.length - 1 ? element("b", "", name) : `${name} › `);
      });
      if (this.session.shared !== null) {
        this.stackLine.append(`, running code shared by ${shortName(this.session.shared.path)}`);
      }
    }

    renderConsole(this.consoleNode, this.session.console);
    this.eventCount.textContent = String(this.events.length);
    reveal(this.eventList, event.item);
    this.code.highlight(event, this.session);

    if (this.session.finished) {
      this.conclude();
    } else if (event.kind === "denied") {
      this.setStatus(`denied: ${shortName(event.from.path)} tried ${event.what}`, "deny");
    } else {
      this.setStatus("", "");
    }
    this.setButtons();
  }

  // The one-line verdict once the machine is off.
  conclude() {
    this.stop();
    if (this.events.at(-1).kind === "refused") {
      this.setStatus("Refused to boot: a byte changed after the build.", "deny");
    } else if (this.owned) {
      this.setStatus("Owned: the attacker ran a shell as root.", "deny");
    } else if (this.denied > 0) {
      this.setStatus(`${this.denied} attempts denied. sshd kept serving.`, "ok");
    } else {
      this.setStatus("Nothing denied: honest code runs as before.", "ok");
    }
  }

  inspect(event, item) {
    this.stop();
    for (const other of this.eventList.querySelectorAll(".selected")) {
      other.classList.remove("selected");
    }
    item.classList.add("selected");
    this.code.highlight(event, this.session);
    this.setButtons();
  }

  stepOnce() {
    this.stop();
    const event = this.advance();
    if (event) {
      this.show(event);
    }
    this.setButtons();
  }

  toggleRun() {
    if (this.timer !== null) {
      this.stop();
      this.setButtons();
      return;
    }

    const tick = () => {
      const event = this.advance();
      if (!event) {
        this.stop();
        this.setButtons();
        return;
      }
      this.show(event);
      if (!this.session.finished) {
        this.timer = setTimeout(tick, event.kind === "denied" ? DENIED_MS : STEP_MS);
      }
      this.setButtons();
    };
    this.timer = setTimeout(tick, 0);
    this.setButtons();
  }

  finish() {
    this.stop();
    let last = null;
    for (let event = this.advance(); event; event = this.advance()) {
      last = event;
    }
    if (last) {
      this.show(last);
    }
    this.setButtons();
  }

  stop() {
    if (this.timer !== null) {
      clearTimeout(this.timer);
      this.timer = null;
    }
  }
}

async function main() {
  const [data, machine, monitor] = await Promise.all([
    fetch("data.json").then((response) => response.json()),
    Machine.create(),
    fetch("monitor.bin").then(async (response) => new Uint8Array(await response.arrayBuffer())),
  ]);

  const playground = new Playground(data, machine, monitor);
  const wanted = new URLSearchParams(location.search).get("scenario");
  const first = data.scenarios.find((scenario) => scenario.id === wanted) ?? data.scenarios[0];
  await playground.select(first);

  // For tests and for the curious: the playground, from the console.
  window.xnix = playground;
}

main();
