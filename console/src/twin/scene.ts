// Low-poly 3D scene of the simulated compounding cell. Pure Three.js, no React. Everything that moves or changes is
// set from telemetry by the caller (Twin.tsx); nothing here decides what the cell is doing.
import {
  AmbientLight, BoxGeometry, CanvasTexture, Color, CylinderGeometry, DirectionalLight, DoubleSide, EdgesGeometry, Group,
  HemisphereLight, LineBasicMaterial, LineSegments, Mesh, MeshBasicMaterial, MeshStandardMaterial, PerspectiveCamera,
  PlaneGeometry, PointLight, Scene, SRGBColorSpace, Vector3, WebGLRenderer,
} from "three";
import { ARM_L1, ARM_L2, ARM_Y, BASE, CAB, fk, stationPoint } from "./geometry";

export const PRESETS = ["overview", "syringe", "scale", "vials"] as const;
export type Preset = (typeof PRESETS)[number];

export type Lamp = "armed" | "inhibited" | "tripped" | "unknown";
export type Faults = { plunger: boolean; scale: boolean; sash: boolean; kit: boolean };
export type Status = {
  lamp: Lamp; faults: Faults; sashClosed: boolean; released: boolean; stale: boolean;
  drugLabel: string; diluentLabel: string; spareLabel: string; scaleText: string;
  /** liquid in the vials (sim truth, uL; undefined = unknown) and which fluid the syringe holds */
  diluentUl?: number; drugUl?: number; diluentFluid: Fluid; spareFluid: Fluid; syringeFluid: Fluid;
};
export type Pose = { q1: number; q2: number; syringeUl: number; station: number; moving: boolean; plungerActive: boolean; have: boolean };

// Palette = console/src/tokens.css ("The clean bench"). Signal colours only for safety states; fluids in their real colours.
const COL = { ink: 0x1e2630, ink2: 0x262f3a, steel: 0x8f9ba5, steelLt: 0xc3cbd1, steelDk: 0x4a5663, armed: 0x1e8c5a, inhibited: 0xd08c00, red: 0xc62f2f, grey: 0x5a6b78, glass: 0xd5dbdf, white: 0xeef1f2 };
const LAMP_COLOR: Record<Lamp, number> = { armed: COL.armed, inhibited: COL.inhibited, tripped: COL.red, unknown: COL.grey };
export type Fluid = "ceftriaxone" | "nacl" | "lidocaine" | "none";
const FLUID: Record<Fluid, number> = { ceftriaxone: 0xe7c27a, nacl: 0xd7e6ee, lidocaine: 0xe3ddf0, none: 0xd5dbdf };

const SYR = { tipTravel: 2.3, tipVial: 1.3, tipScale: 0.55, barrelLen: 1.2, needle: 0.35, rodLen: 1.0, capacityUl: 60000 };
const ST_VIALS = { diluent: 1, drug: 2, scale: 3 };

const CAM: Record<Preset, { pos: [number, number, number]; target: [number, number, number] }> = {
  overview: { pos: [0, 5.6, 15.4], target: [0, 3.0, -0.2] },
  syringe: { pos: [2.6, 3.4, 5.2], target: [0, 2.4, 0] },        // target replaced by the live tool position
  scale: { pos: [4.6, 3.0, 6.2], target: [2.3, 1.0, 0.2] },
  vials: { pos: [-2.2, 2.8, 6.2], target: [-2.3, 1.3, 0.7] },
};

function labelTexture(w: number, h: number) {
  const c = document.createElement("canvas"); c.width = w; c.height = h;
  const t = new CanvasTexture(c); t.colorSpace = SRGBColorSpace;
  return { c, t, g: c.getContext("2d")! };
}
const mono = (px: number, bold = false) => `${bold ? "600 " : "400 "}${px}px "Atkinson Hyperlegible Mono", ui-monospace, Menlo, monospace`;
const ui = (px: number, bold = false) => `${bold ? "700 " : "400 "}${px}px "Atkinson Hyperlegible Next", system-ui, sans-serif`;

export class TwinScene {
  readonly renderer: WebGLRenderer;
  private scene = new Scene();
  private cam = new PerspectiveCamera(38, 16 / 9, 0.1, 80);
  private camPos = new Vector3(...CAM.overview.pos);
  private camTarget = new Vector3(...CAM.overview.target);
  private preset: Preset = "overview";
  private fitK = 1;
  private orbit = true;
  private lamp: Lamp = "unknown";
  private lampLight = new PointLight(COL.grey, 60, 0, 1.4);
  private lampBar: Mesh<BoxGeometry, MeshStandardMaterial>;
  private frameLines: LineBasicMaterial;
  private sash = new Group();
  private sashY = 3.0;
  private sashLineMat = new LineBasicMaterial({ color: COL.glass });
  private link1 = new Group(); private link2 = new Group();
  private syr = new Group();
  private fill!: Mesh; private piston!: Mesh; private rod!: Mesh<CylinderGeometry, MeshStandardMaterial>; private thumb!: Mesh<CylinderGeometry, MeshStandardMaterial>;
  private bracketV!: Mesh; private bracketH!: Mesh;
  private tipY = SYR.tipTravel;
  private vialLabels: { tex: ReturnType<typeof labelTexture>; border: Mesh<PlaneGeometry, MeshBasicMaterial>; text: string; role: string; fill: Mesh<CylinderGeometry, MeshStandardMaterial> }[] = [];
  private scaleTex = labelTexture(256, 96); private scaleText = "";
  private scaleBody!: Mesh<BoxGeometry, MeshStandardMaterial>;
  private trayLamp!: Mesh<BoxGeometry, MeshStandardMaterial>;
  private faults: Faults = { plunger: false, scale: false, sash: false, kit: false };
  private lastT = 0;
  private disposables: { dispose(): void }[] = [];

  constructor(canvas: HTMLCanvasElement) {
    this.renderer = new WebGLRenderer({ canvas, antialias: true, powerPreference: "low-power" });
    this.renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 1.5));   // phones report 3x: cap the pixel cost
    this.renderer.outputColorSpace = SRGBColorSpace;
    this.scene.background = new Color(COL.ink);
    this.scene.add(new HemisphereLight(0xeef1f2, 0x1e2630, 1.2), new AmbientLight(0x8f9ba5, 0.45));
    const key = new DirectionalLight(0xffffff, 1.4); key.position.set(-4, 9, 9); this.scene.add(key);
    this.lampLight.position.set(0, CAB.h - 0.4, 0.2); this.scene.add(this.lampLight);
    this.frameLines = new LineBasicMaterial({ color: COL.grey });
    this.lampBar = new Mesh(new BoxGeometry(7, 0.16, 0.34), new MeshStandardMaterial({ color: COL.grey, emissive: COL.grey, emissiveIntensity: 1.4 }));
    this.build();
    this.setSize(canvas.clientWidth || 640, canvas.clientHeight || 360);
    this.applyCamera(1);
  }

  private mat(color: number, extra: Partial<ConstructorParameters<typeof MeshStandardMaterial>[0]> = {}) {
    const m = new MeshStandardMaterial({ color, flatShading: true, roughness: 0.85, metalness: 0.1, ...extra });
    this.disposables.push(m); return m;
  }
  private box(w: number, h: number, d: number, m: MeshStandardMaterial, x = 0, y = 0, z = 0, parent: Group | Scene = this.scene) {
    const g = new BoxGeometry(w, h, d); this.disposables.push(g);
    const me = new Mesh(g, m); me.position.set(x, y, z); parent.add(me); return me;
  }
  private cyl(rt: number, rb: number, h: number, m: MeshStandardMaterial, seg = 10, x = 0, y = 0, z = 0, parent: Group | Scene = this.scene) {
    const g = new CylinderGeometry(rt, rb, h, seg); this.disposables.push(g);
    const me = new Mesh(g, m); me.position.set(x, y, z); parent.add(me); return me;
  }

  private build() {
    const steel = this.mat(COL.steel), steelLt = this.mat(COL.steelLt), ink2 = this.mat(COL.ink2);
    const glassM = this.mat(COL.glass, { transparent: true, opacity: 0.15, depthWrite: false, side: DoubleSide });
    // cabinet: floor, back wall, translucent side walls, four posts, lamp bar
    this.box(CAB.w, 0.3, CAB.d, ink2, 0, -0.15, 0);
    this.box(CAB.w, CAB.h, 0.12, this.mat(COL.steelDk), 0, CAB.h / 2, -CAB.d / 2);
    // HEPA supply housing with a grille hint (context only)
    this.box(CAB.w, 0.5, CAB.d, this.mat(COL.ink2), 0, CAB.h + 0.25, 0);
    const grilleM = this.mat(COL.grey);
    for (let i = -20; i <= 20; i++) this.box(0.04, 0.02, CAB.d - 0.4, grilleM, i * 0.2, CAB.h - 0.01, 0);
    for (const sx of [-1, 1]) this.box(0.08, CAB.h, CAB.d, this.mat(COL.steelDk, { transparent: true, opacity: 0.4 }), sx * CAB.w / 2, CAB.h / 2, 0);
    for (const sx of [-1, 1]) for (const sz of [-1, 1]) this.box(0.2, CAB.h, 0.2, steelLt, sx * CAB.w / 2, CAB.h / 2, sz * CAB.d / 2);
    this.box(CAB.w, 0.2, 0.2, steelLt, 0, CAB.h, CAB.d / 2);
    this.box(CAB.w, 0.2, 0.2, steelLt, 0, CAB.h, -CAB.d / 2);
    this.lampBar.position.set(0, CAB.h - 0.25, 0.4); this.scene.add(this.lampBar);
    this.disposables.push(this.lampBar.geometry, this.lampBar.material);
    const edges = new EdgesGeometry(new BoxGeometry(CAB.w, CAB.h, CAB.d)); this.disposables.push(edges);
    const frame = new LineSegments(edges, this.frameLines); frame.position.set(0, CAB.h / 2, 0); this.scene.add(frame);

    // glass sash at the front; moves between two poses (the telemetry only says closed/open)
    const sg = new BoxGeometry(CAB.w - 0.3, 5.7, 0.05); this.disposables.push(sg);
    const sashGlass = new Mesh(sg, glassM); this.sash.add(sashGlass);
    const sashEdges = new LineSegments(new EdgesGeometry(sg), this.sashLineMat); this.sash.add(sashEdges);
    this.box(CAB.w - 0.3, 0.12, 0.14, steelLt, 0, -2.85, 0.04, this.sash);        // handle bar
    this.sash.position.set(0, this.sashY, CAB.d / 2 + 0.1); this.scene.add(this.sash);

    // arm: pedestal, shoulder, two links (rotation about Y; direction angle q = rotation.y * -1)
    this.cyl(0.34, 0.5, ARM_Y - 0.2, steelLt, 10, BASE.x, (ARM_Y - 0.2) / 2, BASE.z);
    this.cyl(0.36, 0.36, 0.34, steel, 10, BASE.x, ARM_Y, BASE.z);
    this.link1.position.set(BASE.x, ARM_Y, BASE.z); this.scene.add(this.link1);
    this.box(ARM_L1, 0.24, 0.34, steelLt, ARM_L1 / 2, 0, 0, this.link1);
    this.link2.position.set(ARM_L1, 0, 0); this.link1.add(this.link2);
    this.cyl(0.3, 0.3, 0.4, steel, 10, 0, 0, 0, this.link2);                    // elbow
    this.box(ARM_L2 + 0.55, 0.22, 0.3, steelLt, (ARM_L2 + 0.55) / 2, 0, 0, this.link2);   // link 2 with a tail past the tool point
    // tool bracket (hangs from the tail, holds the syringe flange); repositioned every frame
    const brM = this.mat(COL.steel);
    this.bracketV = this.box(0.1, 1, 0.1, brM, 0, 0, 0); this.bracketH = this.box(0.4, 0.08, 0.1, brM, 0, 0, 0);

    // vial rack + vials (labels from the kit barcodes in telemetry)
    const rackM = this.mat(COL.steel);
    const dil = stationPoint(ST_VIALS.diluent), drug = stationPoint(ST_VIALS.drug);
    this.box(3.6, 0.2, 2.2, rackM, (dil.x + drug.x) / 2, 0.3, (dil.z + drug.z) / 2);
    // three slots: diluent, drug, and a spare stocked look-alike the arm never visits (the Lidocaine Test vial)
    this.box(1.1, 0.2, 1.1, rackM, -3.45, 0.3, dil.z);
    this.makeVial(dil.x, dil.z, "Diluent slot"); this.makeVial(drug.x, drug.z, "Drug slot"); this.makeVial(-3.45, dil.z, "Spare, not in kit");

    // scale: base, pan, readout board
    const sp = stationPoint(ST_VIALS.scale);
    this.scaleBody = this.box(1.7, 0.3, 1.7, this.mat(COL.steel), sp.x, 0.15, sp.z);
    this.box(1.3, 0.08, 1.3, this.mat(COL.white), sp.x, 0.34, sp.z);
    const board = this.box(1.9, 0.7, 0.1, this.mat(COL.ink2), sp.x, 0.95, sp.z - 1.25);
    board.rotation.x = -0.25;
    const sm = new MeshBasicMaterial({ map: this.scaleTex.t }); this.disposables.push(sm, this.scaleTex.t);
    const sg2 = new PlaneGeometry(1.8, 0.62); this.disposables.push(sg2);
    const screen = new Mesh(sg2, sm); screen.position.set(0, 0, 0.06); board.add(screen);

    // output tray (front right) with a lamp that mirrors the controller state RELEASED
    this.box(1.8, 0.1, 1.1, this.mat(COL.steel), 3.2, 0.05, 1.9);
    this.box(1.8, 0.2, 0.08, steelLt, 3.2, 0.2, 2.42);
    this.trayLamp = this.box(0.3, 0.1, 0.1, this.mat(COL.grey, { emissive: COL.grey, emissiveIntensity: 0.4 }), 3.9, 0.24, 2.42);
    const tl = labelTexture(256, 64); tl.g.fillStyle = "#1e2630"; tl.g.fillRect(0, 0, 256, 64);
    tl.g.fillStyle = "#eef1f2"; tl.g.font = ui(30, true); tl.g.textAlign = "center"; tl.g.fillText("Output tray", 128, 42); tl.t.needsUpdate = true;
    const tg = new PlaneGeometry(1.4, 0.35); this.disposables.push(tg, tl.t);
    const tm = new Mesh(tg, new MeshBasicMaterial({ map: tl.t })); tm.position.set(3.2, 0.2, 2.47); this.scene.add(tm);

    // syringe: origin at the needle tip, +y up
    const barrelM = this.mat(COL.glass, { transparent: true, opacity: 0.28, depthWrite: false });
    this.cyl(0.012, 0.012, SYR.needle, this.mat(COL.white), 6, 0, SYR.needle / 2, 0, this.syr);
    this.cyl(0.06, 0.1, 0.12, this.mat(COL.steelLt), 8, 0, SYR.needle + 0.04, 0, this.syr);
    this.cyl(0.17, 0.17, SYR.barrelLen, barrelM, 12, 0, SYR.needle + SYR.barrelLen / 2, 0, this.syr);
    this.cyl(0.26, 0.26, 0.05, this.mat(COL.white), 12, 0, SYR.needle + SYR.barrelLen, 0, this.syr);   // flange
    const fg = new CylinderGeometry(0.15, 0.15, SYR.barrelLen, 12); fg.translate(0, SYR.barrelLen / 2, 0); this.disposables.push(fg);
    this.fill = new Mesh(fg, this.mat(FLUID.ceftriaxone, { transparent: true, opacity: 0.85, emissive: FLUID.ceftriaxone, emissiveIntensity: 0.15 }));
    this.fill.position.y = SYR.needle; this.syr.add(this.fill);
    this.piston = this.cyl(0.155, 0.155, 0.06, this.mat(0x10181e), 12, 0, SYR.needle, 0, this.syr);
    this.rod = this.cyl(0.05, 0.05, SYR.rodLen, this.mat(COL.white, { emissive: COL.red, emissiveIntensity: 0 }), 8, 0, SYR.needle + SYR.rodLen / 2, 0, this.syr);
    this.thumb = this.cyl(0.2, 0.2, 0.04, this.mat(COL.white, { emissive: COL.red, emissiveIntensity: 0 }), 12, 0, SYR.needle + SYR.rodLen, 0, this.syr);
    this.scene.add(this.syr);
  }

  private makeVial(x: number, z: number, role: string) {
    const glassM = this.mat(COL.glass, { transparent: true, opacity: 0.3, depthWrite: false });
    this.cyl(0.4, 0.4, 1.1, glassM, 12, x, 0.4 + 0.55 + 0.1, z);
    const vg = new CylinderGeometry(0.36, 0.36, 1.0, 12); vg.translate(0, 0.5, 0); this.disposables.push(vg);
    const fillM = new MeshStandardMaterial({ color: FLUID.none, transparent: true, opacity: 0.8, roughness: 0.4 }); this.disposables.push(fillM);
    const fill = new Mesh(vg, fillM); fill.position.set(x, 0.45, z); fill.visible = false; this.scene.add(fill);
    this.cyl(0.22, 0.26, 0.2, this.mat(COL.steelLt), 10, x, 0.4 + 1.1 + 0.2, z);
    this.cyl(0.2, 0.2, 0.08, this.mat(0x10181e), 10, x, 0.4 + 1.1 + 0.34, z);
    const tex = labelTexture(320, 200);
    const lg = new PlaneGeometry(0.78, 0.5), bg = new PlaneGeometry(0.86, 0.58); this.disposables.push(lg, bg, tex.t);
    const border = new Mesh(bg, new MeshBasicMaterial({ color: COL.steel })); border.position.set(x, 1.1, z + 0.405);
    const label = new Mesh(lg, new MeshBasicMaterial({ map: tex.t })); label.position.set(x, 1.1, z + 0.41);
    this.scene.add(border, label);
    this.vialLabels.push({ tex, border, text: "\u0000", role, fill });
  }

  private drawVial(i: number, text: string) {
    const v = this.vialLabels[i]; if (v.text === text) return; v.text = text;
    const { g, c, t } = v.tex; const [id, lot, exp] = text.split("|");
    // a pharmacy vial label: white paper, graphite text, slot role above a thin rule
    g.fillStyle = "#ffffff"; g.fillRect(0, 0, c.width, c.height);
    g.fillStyle = "#1e2630"; g.fillRect(0, 36, c.width, 2);
    g.fillStyle = "#5a6b78"; g.font = ui(22); g.textAlign = "center"; g.fillText(v.role, c.width / 2, 26);
    g.fillStyle = "#1e2630";
    const name = !text ? "" : id.startsWith("CEFTRIAXONE") ? "cefTRIAXone" : id.startsWith("NACL") ? "NaCl 0.9 %" : id.startsWith("LIDO") ? "Lidocaine 1 %" : id;
    if (!text) { g.font = ui(30, true); g.fillText("Empty", c.width / 2, 120); }
    else {
      g.font = ui(name.length > 11 ? 36 : 44, true); g.fillText(name, c.width / 2, 98);
      g.font = mono(22); g.fillText(id, c.width / 2, 132); g.fillText([lot, exp].filter(Boolean).join("  "), c.width / 2, 170);
    }
    t.needsUpdate = true;
  }

  private drawScale(text: string, bad: boolean) {
    if (this.scaleText === text + bad) return; this.scaleText = text + bad;
    const { g, c, t } = this.scaleTex;
    g.fillStyle = "#18202a"; g.fillRect(0, 0, c.width, c.height);
    g.fillStyle = bad ? "#ff8a80" : "#eef1f2"; g.font = mono(text.length > 9 ? 38 : 54, true); g.textAlign = "center"; g.fillText(text, c.width / 2, 64);
    t.needsUpdate = true;
  }

  setSize(w: number, h: number) {
    this.renderer.setSize(w, h, false);
    this.cam.aspect = w / Math.max(1, h);
    this.cam.updateProjectionMatrix();
    // keep the whole cabinet in frame: pull the camera back on narrower canvases (portrait phones)
    this.fitK = Math.max(1, 1.34 / this.cam.aspect);
  }
  setPreset(p: Preset) { this.preset = p; }
  setOrbit(on: boolean) { this.orbit = on; }

  /** Apply the status derived from the NEWEST telemetry (lamp, faults, labels). Cheap; call whenever telemetry changes. */
  setStatus(s: Status) {
    this.lamp = s.stale ? "unknown" : s.lamp;
    this.faults = s.faults;
    this.sashTarget = s.sashClosed ? 3.0 : 6.5;
    this.drawVial(0, s.diluentLabel); this.drawVial(1, s.drugLabel); this.drawVial(2, s.spareLabel);
    const setFill = (i: number, ul: number | undefined, cap: number, fl: Fluid) => {
      const f = this.vialLabels[i].fill, frac = ul === undefined ? 0 : Math.min(1, Math.max(0, ul / cap));
      f.visible = frac > 0.01 && !s.stale; f.scale.y = Math.max(0.01, frac); f.material.color.setHex(FLUID[fl]);
    };
    setFill(0, s.diluentLabel ? s.diluentUl : 0, 100000, s.diluentFluid);
    setFill(1, s.drugUl, 20000, "ceftriaxone");
    setFill(2, s.spareLabel ? 20000 : 0, 20000, s.spareFluid);          // spare vial: stocked, untouched (drawn full)
    const sm = this.fill.material as MeshStandardMaterial, sf = FLUID[s.syringeFluid];
    sm.color.setHex(sf); sm.emissive.setHex(sf);
    this.drawScale(s.scaleText, s.faults.scale || s.stale);
    const rel = s.released && !s.stale;
    this.trayLamp.material.color.setHex(rel ? COL.white : COL.grey); this.trayLamp.material.emissive.setHex(rel ? COL.white : COL.grey);
    this.trayLamp.material.emissiveIntensity = rel ? 1.6 : 0.2;
  }
  private sashTarget = 3.0;

  /** Draw one frame. `pose` is interpolated between two real samples (never extrapolated). `now` in ms. */
  render(now: number, pose: Pose) {
    const dt = Math.min(0.1, Math.max(0, (now - this.lastT) / 1000)); this.lastT = now;
    const k = 1 - Math.exp(-dt / 0.18);                                   // exponential smoothing of purely visual transitions
    const lc = LAMP_COLOR[this.lamp];
    this.lampBar.material.color.setHex(lc); this.lampBar.material.emissive.setHex(lc);
    this.lampLight.color.setHex(lc); this.frameLines.color.setHex(lc);
    const pulse = 0.5 + 0.5 * Math.sin(now / 1000 * Math.PI * 4);          // 2 Hz
    // arm
    const f = fk(pose.q1, pose.q2);
    this.link1.rotation.y = -f.a; this.link2.rotation.y = -(f.b - f.a);
    // syringe height: discrete station state eased visually (the telemetry has no vertical axis)
    const down = !pose.moving && (pose.station === ST_VIALS.diluent || pose.station === ST_VIALS.drug || pose.station === ST_VIALS.scale);
    const tipTarget = down ? (pose.station === ST_VIALS.scale ? SYR.tipScale : SYR.tipVial) : SYR.tipTravel;
    this.tipY += (tipTarget - this.tipY) * k;
    this.syr.position.set(f.tool.x, this.tipY, f.tool.z);
    const frac = Math.min(1, Math.max(0, pose.syringeUl / SYR.capacityUl));
    this.fill.visible = frac > 0.002; this.fill.scale.y = Math.max(0.001, frac);
    const pistonY = SYR.needle + SYR.barrelLen * frac;
    this.piston.position.y = pistonY; this.rod.position.y = pistonY + SYR.rodLen / 2; this.thumb.position.y = pistonY + SYR.rodLen;
    // bracket: from the link-2 tail down to the syringe flange
    const dx = Math.cos(f.b), dz = Math.sin(f.b), flangeY = this.tipY + SYR.needle + SYR.barrelLen;
    const bx = f.tool.x + 0.4 * dx, bz = f.tool.z + 0.4 * dz, top = ARM_Y - 0.11, len = top - flangeY;
    this.bracketV.position.set(bx, flangeY + len / 2, bz); this.bracketV.scale.y = Math.max(0.01, len);
    this.bracketH.position.set(f.tool.x + 0.2 * dx, flangeY, f.tool.z + 0.2 * dz); this.bracketH.rotation.y = -f.b;
    // fault flashing (red only for faults): the affected part pulses
    const fl = (on: boolean) => (on ? 0.35 + 0.65 * pulse : 0);
    const rodGlow = fl(this.faults.plunger);
    this.rod.material.emissiveIntensity = rodGlow; this.thumb.material.emissiveIntensity = rodGlow;
    this.scaleBody.material.emissive.setHex(COL.red); this.scaleBody.material.emissiveIntensity = fl(this.faults.scale) * 0.9;
    this.sashY += (this.sashTarget - this.sashY) * k; this.sash.position.y = this.sashY;
    this.sashLineMat.color.setHex(this.faults.sash && pulse > 0.5 ? COL.red : COL.glass);
    this.vialLabels.forEach((v, i) => v.border.material.color.setHex(this.faults.kit && i === 0 && pulse > 0.5 ? COL.red : COL.steelDk));
    this.applyCamera(k, f.tool.x, f.tool.z, now);
    this.renderer.render(this.scene, this.cam);
  }

  private applyCamera(k: number, tx = 0, tz = 0, now = 0) {
    const c = CAM[this.preset];
    const target = new Vector3(...c.target);
    const off = new Vector3(c.pos[0] - c.target[0], c.pos[1] - c.target[1], c.pos[2] - c.target[2]);
    if (this.preset === "syringe") { target.set(tx, this.tipY + 0.9, tz); }
    off.multiplyScalar(this.preset === "overview" ? this.fitK : Math.max(1, 1.1 / this.cam.aspect));
    if (this.orbit) off.applyAxisAngle(new Vector3(0, 1, 0), (this.preset === "overview" ? 0.46 : 0.3) * Math.sin(now / 1000 * 0.16));   // slow sweep, +-26 / +-17 deg
    const pos = target.clone().add(off);
    this.camTarget.lerp(target, k); this.camPos.lerp(pos, k);
    this.cam.position.copy(this.camPos); this.cam.lookAt(this.camTarget);
  }

  dispose() {
    this.disposables.forEach((d) => d.dispose());
    this.sashLineMat.dispose(); this.frameLines.dispose();
    this.renderer.dispose();
  }
}
