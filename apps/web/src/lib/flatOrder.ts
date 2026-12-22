// Flat numbers are text ("12", "12A"), so the database sorts them 1, 10, 11, 2.
// This is the order people expect: by floor, then 1, 2, 3 … 10.
export function byFloorAndNumber(a: { floor: number; number: string }, b: { floor: number; number: string }): number {
  return a.floor - b.floor || a.number.localeCompare(b.number, "en", { numeric: true });
}
