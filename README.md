# CutZero — Zero-Bloat C++20 Circular 2D Nesting & Offcut Lifecycle Engine

**Built for Arbiter Hacks V1 — Theme Track: Rethinking Waste**

CutZero cuts industrial and maker-workshop sheet waste (plywood, MDF, acrylic, aluminum, mild steel, cardboard) by closing the full offcut lifecycle: **measure -> nest leftovers first -> cut -> save with QR tags -> share overflow locally**.

Unlike strawman waste calculators that pretend a carpenter throws away an unbroken half-sheet, **CutZero uses an honest 3-tier leftover physics model**:
- **Customer Parts** (blue): Material cut into the current order.
- **Large Kept Wall Slabs** (amber, typical shop): Slabs `>= 24%` of a full sheet with sufficient width that *even a manual shop leans against the wall instead of throwing in the dumpster*.
- **Unlabeled Medium Scraps** (red dashed in manual mode / green QR-saved in CutZero): Reusable pieces above `min_remnant` (`160×160 mm`) that manual shops lose to dead-stock clutter while CutZero indexes, QR-labels, and reuses automatically.
- **Sawdust & Small Trim** (hatched gray): True unrecoverable blade kerf and slivers below `min_remnant`.

It ships as a **standalone 4.15 MB static C++20 binary** using **~8 MB RAM** at runtime, with zero Electron, zero Node.js, and zero paid API dependencies.

---

## Verified Fair Two-Rack 50-Order Workshop Benchmark (C++20 Native)

Run directly via `./cutzero --benchmark`. Both shops start with the **exact same 6 leftover slabs**, execute the **exact same 50 sequential orders** across 5 materials, and share the **exact same 40-slot physical rack limit**. The Typical Manual Shop *does* keep large slabs (`>= 24%` of a sheet) and *does* reuse obvious half-sheets (`>= 35%` of a sheet) before buying new stock:

| Metric | Typical Manual Shop (40-Slot Wall Pile) | CutZero Circular Shop (40-Slot QR Rack) | Improvement |
| :--- | :---: | :---: | :---: |
| New Sheets Purchased | 58 | 57 | **-1 sheet (-1.72%)** |
| Landfill Waste Rate (%) | 20.13% | 2.49% | **-17.65 pp** |
| Landfill Waste Area (m²) | 41.85 | 4.47 | **-37.39 m²** |
| Landfill Waste Weight (kg) | 444.14 | 45.28 | **-398.86 kg (-89.81%)** |
| Embodied CO₂e (kg) | 3,799.07 | 3,762.59 | **-36.48 kg CO₂e** |
| New Sheet Spend ($) | $6,234.91 | $6,176.86 | **-$58.05** |

**Lifecycle Telemetry (50 Sequential Orders)**
- Manual shop large wall slabs reused (`>= 35%` sheet): `32`
- Manual shop slabs kept on wall (`>= 24%` sheet): `37`
- CutZero QR-indexed remnants reused: `54`
- CutZero remnants harvested into 40-slot QR rack: `358`
- CutZero overflow routed to Local Leftover Exchange: `270` (`372.05 kg`)
- Total layouts evaluated: `206,450` (`366.52 ms` avg solve time per order across hardware threads)
- Automated verification: **42/42 checks passed**, including **200/200 randomized property-based fuzz trials** (100 Guillotine + 100 MaxRects)
- Runtime memory footprint (measured on Windows 11, 16 threads): **~8 MB WorkingSet64**

---

## Core Architecture

```text
[1. Frictionless Intake]
   ├── Smart Cut-List Parser (loose workshop text / CSV -> typed parts + grain flags)
   └── Photo Board Measurer (C++20 4-Point DLT Homography + 2D affine fallback, <0.5mm synthetic error)
              │
              ▼
[2. Multi-Threaded C++20 Solver Core (src/core/)]
   ├── Dual-Mode Physics: Panel Saw Guillotine Cut-Tree & CNC/Laser MaxRects
   ├── Physical Constraints: Kerf width deduction, grain lock, strict material isolation
   ├── Honest 3-Tier Leftover Accounting (Parts / Kept Slab / QR Remnant / Scrap)
   └── Deterministic 16-candidate heuristic tournament + parallel Simulated Annealing
              │
              ▼
[3. Circular Lifecycle & Impact Engine]
   ├── Disjoint Remnant Harvesting (mints REM-xxx IDs back into live rack)
   ├── Embodied Impact Accounting (m², kg, CO₂e, USD vs. realistic Manual Shop)
   └── Local Leftover Exchange (routes surplus offcuts to nearby maker labs)
              │
              ▼
[4. Embedded Micro-Server & Zero-Framework CAD Studio (web/)]
   ├── 1. Cutting Studio (3-step guide, plain-English board summaries, saw playback)
   ├── 2. Photo Board Measurer (drag 4 cyan ref + 4 amber board corners)
   ├── 3. Local Leftover Exchange (proximity radar & claim flow)
   └── 4. Printable Cut Plan & QR Stickers (@media print white-paper traveler)
```

---

## Quick Start

### Windows (MSYS2 MinGW64 / `g++` 15+)
```powershell
.\build.ps1
.\cutzero.exe --test
.\cutzero.exe --benchmark
.\cutzero.exe --serve --port 8080
```
Open `http://127.0.0.1:8080` in any browser.

### Linux / macOS
```bash
make
./cutzero --test
./cutzero --benchmark
./cutzero --serve --port 8080
```

### Docker (Deployxa / Cloud Hosting)
```bash
docker build -t cutzero .
docker run -p 8080:8080 cutzero
```
