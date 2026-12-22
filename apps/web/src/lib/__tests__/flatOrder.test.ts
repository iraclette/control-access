import { describe, expect, it } from "vitest";
import { byFloorAndNumber } from "@/lib/flatOrder";

describe("byFloorAndNumber", () => {
  it("sorts by floor, then by number as a number and not as text", () => {
    const flats = [
      { floor: 3, number: "16" },
      { floor: 2, number: "10" },
      { floor: 2, number: "2" },
      { floor: 2, number: "1" },
      { floor: 2, number: "12A" },
      { floor: 2, number: "12" },
    ];
    expect(flats.sort(byFloorAndNumber).map((f) => f.number)).toEqual(["1", "2", "10", "12", "12A", "16"]);
  });
});
