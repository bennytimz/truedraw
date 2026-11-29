// Geometry of the simulated cell for the 3D twin. Units: 1 scene unit = 100 mm.
// ARM_L1/ARM_L2 and STATION_Q are COPIES of the constants in qnx/plant/plant.c (the simulated plant owns them);
// tests/host/test_geometry.py fails if the two copies differ. Joint angles themselves always come from telemetry.

export const ARM_L1 = 2.6;   // plant.c ARM_L1_MM 260
export const ARM_L2 = 2.2;   // plant.c ARM_L2_MM 220
/** Station joint angles (millidegrees): HOME, DILUENT, DRUG, SCALE (plant.c STN_Q_MDEG). */
export const STATION_Q: ReadonlyArray<readonly [number, number]> = [[46951, 96828], [92252, 90301], [69248, 87495], [11404, 85086]];
export const STATIONS = ["HOME", "DILUENT", "DRUG", "SCALE"] as const;

/** Arm base in scene coordinates; plant x -> scene X, plant y (away from the base) -> scene Z. */
export const BASE = { x: 0, z: -2.2 };
export const ARM_Y = 5.3;                 // height of the arm links
export const CAB = { w: 9, d: 5.5, h: 7 }; // cabinet interior

const D2R = Math.PI / 180000; // millidegrees -> radians
export const mdegToRad = (m: number) => m * D2R;

/** Forward kinematics of the 2-link arm: tool point and elbow, in scene coordinates. */
export function fk(q1mdeg: number, q2mdeg: number) {
  const a = mdegToRad(q1mdeg), b = mdegToRad(q1mdeg + q2mdeg);
  const ex = ARM_L1 * Math.cos(a), ey = ARM_L1 * Math.sin(a);
  return {
    elbow: { x: BASE.x + ex, z: BASE.z + ey },
    tool: { x: BASE.x + ex + ARM_L2 * Math.cos(b), z: BASE.z + ey + ARM_L2 * Math.sin(b) },
    a, b,
  };
}
export const stationPoint = (i: number) => fk(STATION_Q[i][0], STATION_Q[i][1]).tool;
