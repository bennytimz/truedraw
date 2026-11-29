# TrueDraw --- Master Technical Strategy & Agent Handoff

**Prepared:** 27 November 2026\
**Project:** TrueDraw --- "Every dose, measured."\
**Hackathon:** QNX Global Hackathon 2026\
**Track:** Robotics & Medical\
**Founder/developer:** Pharmacy student, University of Ibadan, Nigeria\
**Development environment:** Ubuntu + Claude Code (terminal)\
**Current stage:** Planning only; implementation has not started\
**Known laptop:** Intel Core i5-1155G7 (11th Gen, 2.50 GHz), 8 GB RAM,
approximately 70 GB free storage\
**Deadline:** 15 December 2026, 8:00 pm West Africa Time (GMT+1)\
**Document purpose:** Give another AI/software agent the complete
project context, technical direction, risks, recommendations,
constraints, and execution priorities. Treat this as the working
strategic brief, not permission to make unsafe clinical claims or to
invent implementation evidence.

------------------------------------------------------------------------

# 0. Instructions to the receiving agent

You are joining an active hackathon project called **TrueDraw**. Your
job is to help turn the concept into a technically credible,
demonstrable QNX 8.0 project within a short deadline.

Before proposing implementation, read this entire document. Then:

1.  **Audit feasibility.** Separate what is achievable before the
    deadline from stretch goals. Be candid.
2.  **Verify QNX facts against official QNX 8.0 documentation.** Do not
    assume APIs, command-line flags, scheduler semantics,
    security-policy syntax, HAM behaviour, resource-manager interfaces,
    or filesystem behaviour from another QNX release.
3.  **Do not invent evidence.** A feature is not complete because a file
    exists, a mock UI displays it, or a README says it works. It is
    complete only after it builds and runs on the QNX target and the
    relevant behaviour is tested.
4.  **Establish the QNX environment before building the product.** The
    first milestone is a working QNX 8.0 target in QEMU and a tiny
    QNX-native program. Then prove one real resource-manager/device
    interaction.
5.  **Keep the founder in control of decisions.** Explain trade-offs in
    plain language. Give exact commands and identify where each command
    runs (Ubuntu terminal, QNX target shell, or browser).
6.  **Use small, verifiable increments.** Each task should have a clear
    acceptance test and a commit. Avoid generating a giant codebase in
    one pass.
7.  **Do not silently change the product concept.** The product is a
    real-time, safety-oriented robotic IV-compounding software platform
    with a simulated robotic cell. The robot is simulated; the QNX
    control and safety software must be real.
8.  **Treat all clinical content as untrusted until sourced and
    reviewed.** Never make up a dose, dilution, concentration,
    compatibility, specific gravity, or tolerance.
9.  **Do not claim medical-device certification, clinical validation, or
    suitability for patient care.** This is a research/hackathon
    prototype only.
10. **At every milestone, report:** files changed, commands run, exact
    target used, test output, known limitations, and what remains
    unverified.

If the original Master Plan and this document conflict, preserve the
original concept and flag the conflict to the founder. This document
contains recommended refinements, not authority to overwrite founder
decisions without discussion.

------------------------------------------------------------------------

# 1. Executive summary

## 1.1 What TrueDraw is

**TrueDraw is a safety-oriented, real-time software platform for a
simulated robotic IV-compounding cell, built on QNX 8.0.**

It demonstrates how an automated compounding system could reduce
preventable preparation errors by combining:

-   A human pharmacist approval gate.
-   A deterministic clinical rule engine.
-   Ingredient and diluent identity checks.
-   A QNX-native real-time controller.
-   A separately supervised safety monitor/interlock.
-   Simulated robotic actuators and sensors behind hardware-like driver
    interfaces.
-   Independent gravimetric verification.
-   QNX process isolation, message passing, scheduling, security policy
    and recovery mechanisms.
-   An auditable event history and dose certificate.
-   An optional AI copilot that drafts prescription data but has **no
    authority to control the robot**.

**Core positioning:** "A safety-assured, real-time robotic IV
compounding platform in which AI is deliberately untrusted."

**Tagline:** "Every dose, measured."

## 1.2 The central thesis

The project should not be presented as "AI that compounds IV
medication." That framing creates safety, credibility and technical
problems.

The stronger proposition is:

> AI may help interpret an order, but it is not trusted to make the
> final clinical decision or operate the robot. A pharmacist approves
> the order. Deterministic rules validate it. QNX processes enforce
> timing, isolation and control boundaries. Independent checks verify
> the physical result. If anything is uncertain, the system stops and
> requires human review.

This is the project's defining architectural principle. Repeat it in the
code, UI, demo, README and judging presentation.

## 1.3 Why this can stand out

Many hackathon projects will use QNX as a platform label while most of
the product runs elsewhere. TrueDraw can demonstrate actual QNX
capabilities through:

-   QNX-native processes and IPC.
-   A real QNX control loop.
-   A QNX resource manager exposing simulated device interfaces.
-   QNX scheduling and timing measurements.
-   QNX security policy restricting access to actuator interfaces.
-   QNX crash supervision/recovery, if implemented and verified.
-   QNX kernel tracing and reproducible evidence.

The strongest judging story is not the 3D robot by itself. It is the
proof that the control and safety architecture is genuinely running on
QNX and remains constrained under faults and adversarial AI input.

------------------------------------------------------------------------

# 2. Original product concept and workflow

The original plan describes eight gated stages. Keep this as the
conceptual product workflow:

1.  **Order intake:** A structured form, free text, or prescription
    image enters the system. An optional AI copilot proposes structured
    fields: patient identifier, weight, drug, dose, route, diluent and
    final volume.
2.  **Pharmacist verification:** A human pharmacist reviews the source
    and the draft, resolves uncertainty and signs. No compounding is
    permitted without the required human approval.
3.  **Deterministic rule check:** A non-AI rules engine validates the
    signed order against a versioned drug library: dose limits,
    weight-based limits, maximum concentration, route/diluent
    compatibility and other explicitly sourced rules.
4.  **Kit and identity verification:** Simulated barcode and label
    checks verify the drug, strength, diluent and lot/expiry data. A
    mismatch locks the workflow.
5.  **Reconstitution and draw:** A QNX controller executes a planned
    trajectory through a simulated SCARA-style arm and syringe-plunger
    actuator. Force/position monitoring detects abnormal behaviour such
    as a stuck plunger or occlusion.
6.  **Gravimetric verification:** The simulated syringe is weighed
    before and after. Mass is converted to estimated volume only using
    documented fluid-density assumptions or reviewed values. The result
    is compared with a defined tolerance and uncertainty model.
7.  **Independent safety check:** A separate safety authority
    independently evaluates critical conditions and can inhibit or stop
    actuator motion. It must not merely repeat the controller's own
    decision using the same data path.
8.  **Label, certificate and release:** A dose certificate records order
    identity, drug, dose, measured mass, calculated volume, deviation,
    lot, timestamps, software/library versions, approvals and audit
    reference. Release is blocked unless all required gates pass.

Every stage must have an explicit state, entry conditions, success
conditions, failure conditions, timeout behaviour and audit event.

## 2.1 Suggested state machine

At minimum:

`BOOT → SELF_TEST → HOMING → IDLE → ORDER_PENDING → PHARMACIST_REVIEW → RULE_CHECK → VERIFY_KIT → RECONSTITUTE → DRAW → WEIGH → INDEPENDENT_CHECK → RELEASE_READY → RELEASED`

Failure and safety states:

-   `INHIBITED`
-   `SAFE_STOP`
-   `ESTOP`
-   `QUARANTINE`
-   `FAULT`
-   `RECOVERY_RECONCILIATION`

A safety state must be reachable from every active state. The transition
graph should be explicit and tested. Do not let the UI decide state
transitions.

------------------------------------------------------------------------

# 3. Architecture: recommended trust boundaries

The architecture should have at least three logical trust zones.

## 3.1 Zone A --- QNX control and safety domain

This is the critical core. Keep it small, deterministic and independent
of AI/UI availability.

Candidate processes/modules:

-   `controller`: owns the motion state machine and control loop.
-   `safety_monitor`: independent safety decision process.
-   `safety_interlock`: final actuator-permission authority or
    hardware-interface gate.
-   `rules_engine`: deterministic validation service.
-   `arm_resmgr`: simulated arm device resource manager,
    e.g. `/dev/arm`.
-   `scale_resmgr`: simulated scale resource manager, e.g. `/dev/scale`.
-   `rx_resmgr` or order service: controlled interface for validated
    orders.
-   `plant`: simulated physical plant, running as a distinct process.
-   `journal`: durable state/audit support, with a carefully designed
    recovery protocol.

The precise process split should be chosen after a small QNX prototype.
Avoid unnecessary micro-processes if they add IPC complexity without
improving isolation or clarity.

## 3.2 Zone B --- Untrusted application/AI domain

Candidate components:

-   `ai_gateway`: sends draft order data only.
-   Prescription image/text parser.
-   Optional language-model integration.
-   Web/telemetry bridge.
-   Noncritical analytics.

The AI gateway must not be able to open actuator device paths, attach to
actuator resource managers, send raw motor commands, alter the drug
library, sign an order, bypass the rules engine or change the safety
state.

AI output must be schema-validated and treated as a proposal. Missing or
ambiguous critical data must produce an explicit `UNABLE_TO_DETERMINE`
state, not a guessed value.

## 3.3 Zone C --- Console and digital twin

Recommended stack from the original plan:

-   React + TypeScript.
-   Three.js for the simulated cell.
-   A telemetry bridge receiving actual QNX telemetry.
-   Five main screens: order queue, verification, cell, fault lab,
    certificate/audit.

The browser should visualize state. It must not calculate robot motion,
issue direct actuator commands, or become the authoritative safety
system.

The frontend may request high-level operations through a narrowly scoped
API, but all commands must be revalidated by QNX services.

## 3.4 Data-flow principle

Preferred flow:

`Order input → AI draft (optional) → human pharmacist approval → deterministic rules → verified kit → QNX controller → driver interface → simulated plant`

The safety monitor/interlock independently observes the relevant state
and has authority to inhibit actuator permission.

The UI observes telemetry and submits permitted high-level requests. It
is not in the control loop.

The AI gateway has no direct route to `/dev/arm` or any equivalent
actuator interface.

------------------------------------------------------------------------

# 4. Most important architectural refinement: independent safety interlock

The original plan includes a separate safety monitor that recomputes the
expected dose and must agree with the controller. Strengthen this into a
clearly specified **independent safety interlock**.

## 4.1 Required properties

-   Default state is **INHIBITED** until the safety authority has
    completed its own checks.
-   Loss of communication, process failure, invalid state, stale
    telemetry or timeout must not grant permission.
-   The controller cannot unilaterally grant itself permission to move.
-   The interlock checks a narrowly defined set of conditions before
    enabling motion.
-   The interlock can revoke permission at any time.
-   The physical/simulated driver layer must enforce the permission
    check, not merely the frontend.
-   A fault or disagreement leads to `SAFE_STOP` or `QUARANTINE`, with a
    reason code and audit event.
-   Re-arming requires a deliberate, logged recovery procedure.

## 4.2 Avoid a circular or fake safety design

Do not build a design where the controller asks the monitor for
permission, the monitor blindly trusts the controller's "safe" flag, and
the driver accepts motion because the UI says so.

Define: - Who owns the authoritative safety state. - Which independent
signals the safety authority receives. - How freshness and sequence
numbers are checked. - What happens when a message is delayed,
duplicated, malformed or missing. - How the actuator path
physically/software-wise enforces the inhibit. - How the system proves
the AI process cannot bypass the gate.

The monitor should use independent calculations or checks where
practical. Where the same sensor or source data must be shared, document
the common-cause limitation instead of calling it fully independent.

## 4.3 Safety interlock states

Suggested: - `INHIBITED`: motion not permitted. - `ARMED`: required
preconditions satisfied; only permitted commands may execute. -
`TRIPPED`: a fault occurred; motion disabled until a deliberate
reset/reconciliation.

A state diagram and transition tests are essential.

------------------------------------------------------------------------

# 5. QNX 8.0: what must be real

This project only earns technical credibility if the QNX functionality
is implemented and demonstrated. Maintain a feature evidence matrix with
columns:

`Feature | QNX API/tool | source file | target build | runtime proof | test ID | status`

Never mark a feature complete based only on code generation.

## 5.1 Priority QNX capabilities

### A. QNX message passing

Use QNX-native message passing where appropriate:

-   `MsgSend`
-   `MsgReceive`
-   `MsgReply`
-   Pulses for asynchronous notifications where justified.

Define IPC contracts with: - Versioned message structures. - Explicit
message IDs. - Length and range validation. - Request IDs and sequence
numbers. - Timeouts and failure behaviour. - Clear ownership of each
state variable. - No trust in caller-supplied identity or values without
validation.

Demonstrate a real request/reply path and a trace/log showing the
process interaction.

### B. Resource managers

A custom resource manager is a strong QNX-specific demonstration.
Candidate interfaces:

-   `/dev/arm`
-   `/dev/scale`
-   `/dev/rx` (only if useful)

Expose a small, coherent set of operations. Do not pretend a normal file
is a resource manager. The demo should show the resource manager running
on QNX and a client interacting with it.

Security-sensitive resource-manager attachment may use APIs such as
`secpol_resmgr_attach()` where supported and appropriate. Verify the
exact API and policy behaviour in QNX 8.0 documentation before
implementation.

### C. Scheduling and control loop

A fixed-rate control loop can demonstrate real-time design.

Potential mechanisms include: - `SCHED_FIFO` for the control thread,
after careful priority analysis. - High-resolution timers/absolute-time
wakeups. - CPU affinity/runmask only if the chosen QEMU setup and target
support make it meaningful. - A lower-priority, budget-limited AI
gateway using sporadic scheduling if the feature is supported and
correctly configured.

Do not choose a 1 kHz target merely because it sounds impressive. Start
conservatively, measure the actual QEMU behaviour, and report the
highest stable rate and observed jitter. Do not claim hard-real-time
performance from QEMU measurements.

### D. Security policies

Build a real QNX security policy that denies the AI gateway access to
actuator interfaces.

The strongest demonstration: 1. Start the QNX system with the policy
active. 2. Run the AI gateway under its intended restricted
identity/abilities. 3. Attempt to open `/dev/arm` or otherwise reach the
actuator resource manager. 4. Show the kernel-enforced denial and a
clear error. 5. Show that an allowed high-level draft-order message
still works.

A UI-only "access denied" banner is not evidence.

Use `procmgr_ability()` or other documented mechanisms only as a
verified fallback if full security-policy setup becomes a blocker.
Document the difference and do not claim full policy enforcement if it
is not active.

### E. High Availability Manager (HAM)

HAM supervision/restart is valuable if it can be implemented and tested
in time.

Important correction to the original plan: **do not automatically resume
an interrupted physical preparation merely because the controller
restarted and read a journal.** A journal records software state, not
necessarily the true physical state.

Safe recovery should: 1. Detect that the controller died. 2. Inhibit
actuator permission. 3. Recover the last durable event/state. 4.
Reconcile physical/simulated sensor state with the journal. 5. Determine
whether the current syringe, vial, tubing and preparation state are
known and trustworthy. 6. If uncertainty remains, quarantine the
preparation and require human review. 7. Only continue from a state that
has been explicitly proven safe and recoverable.

For the hackathon simulation, demonstrate controller restart plus safe
quarantine/reconciliation. This is more credible than a dramatic
"automatic resume" claim.

### F. Power-Safe filesystem and journaling

Use a durable journal only after verifying the target filesystem and
configuration.

Persist: - State transition events. - Order and preparation IDs. -
Command intent and acknowledgement. - Sensor observations needed for
reconciliation. - Safety trips and operator actions.

Use append-only or tamper-evident event semantics where practical. Make
writes atomic/consistent and test interruption at different points.

Do not claim the journal proves what physically happened. It is one
source of recovery evidence.

### G. Kernel event tracing

Use QNX tracing tools (e.g. `tracelogger` and System Profiler where
available) to capture: - Control thread scheduling. - IPC behaviour. -
Deadline misses or delayed wakeups. - CPU contention during AI load. -
Controller restart/recovery events.

Include real trace screenshots or raw trace artifacts in the repository.
Confirm tool availability in the selected QNX package.

### H. Custom QNX image

A reproducible QNX image with the needed applications, configuration and
policy is a strong deliverable. Keep image creation scripted and
document exact build steps. Do not make image creation a blocker before
the first simple QNX application boots.

### I. Hypervisor

Treat QNX Hypervisor as a stretch goal only. Do not begin it until all
core QNX, safety, demo and evidence gates are complete. It is not worth
sacrificing a working QNX controller for an ambitious VM diagram.

## 5.2 QNX claims to verify

The original plan references: - QNX 8.0 / QNX 8.0.6. - Ubuntu 22.04 or
24.04 host support. - QEMU quick-start target image. - `mkqnximage`. -
`secpol_resmgr_attach()`. - `SCHED_FIFO`, sporadic scheduling, thread
runmasks. - HAM and Power-Safe filesystem. - `tracelogger` / System
Profiler. - QNX OS for Safety and IEC 62304 Class C.

Verify every exact claim against official documentation and the actual
licensed SDK/target. Do not imply the standard QNX 8.0 development
environment is itself certified to IEC 62304 Class C. Certification
claims apply to a specific safety product/configuration and process;
TrueDraw is not certified.

------------------------------------------------------------------------

# 6. Digital twin and robotics simulation

## 6.1 Simulation cell

The original concept uses a 4-axis SCARA-style arm, a linear syringe
plunger, a load cell, barcode/label identity station and a
safety-cabinet sash interlock.

Keep the simulation realistic enough to demonstrate meaningful control
and fault handling, but avoid spending the entire schedule on 3D
graphics.

Minimum useful simulated plant: - Arm joint positions and limits. -
Plunger position and velocity. - Plunger force. - Syringe mass. - Fluid
volume. - Vial contents/remaining volume. - Fluid density/specific
gravity parameter with provenance. - Scale noise, drift and settling
time. - Sensor freshness and dropout. - Cabinet/sash interlock state.

The plant should be a separate process behind the same driver contract
that a future physical hardware driver would implement.

## 6.2 Fault injection

Fault injection is a major differentiator. It should be deterministic
and repeatable.

Prioritize: 1. Wrong diluent / wrong vial identity. 2. Ten-fold
dose/decimal error. 3. Stuck plunger or simulated occlusion. 4. Scale
drift or sensor dropout. 5. Controller process crash during a draw. 6.
Stale or out-of-order telemetry. 7. Cabinet/sash opens during motion. 8.
AI prompt injection or malformed output. 9. CPU load on the AI gateway.

For each fault: - Define the initial conditions. - Define the injected
fault. - Define the expected state transition. - Define which component
detects it. - Define the actuator response. - Define whether the
preparation is quarantined. - Record the result automatically.

## 6.3 3D view

Three.js is useful for visual impact, but it is secondary to the working
QNX system.

Recommended order: 1. Prove QNX telemetry. 2. Build a basic
2D/diagrammatic cell view. 3. Add 3D only after the core loop and safety
tests pass. 4. Use telemetry from QNX for all displayed motion and
measurements. 5. Do not smooth or fabricate values in a way that makes
the system appear more stable than it is.

A polished, accurate 2D view is better than a beautiful but fake 3D
robot.

------------------------------------------------------------------------

# 7. Gravimetric verification: make the science defensible

The original concept weighs the syringe before and after, then converts
mass to volume using fluid density. This is valuable, but it needs
careful treatment.

## 7.1 Minimum calculation model

Document the calculation clearly, including: - Tare mass. - Gross
mass. - Net mass. - Density used. - Calculated volume. - Target
volume. - Absolute and percentage deviation. - Allowed tolerance. -
Measurement uncertainty.

Conceptually:

`net_mass = gross_mass - tare_mass`

`estimated_volume = net_mass / density`

`deviation = estimated_volume - target_volume`

`deviation_percent = 100 × deviation / target_volume`

This formula is only valid when the density assumption and measured mass
refer to the same relevant fluid/preparation model. Mixtures, residual
fluid, syringe tare variability, air, temperature and settling may
matter. Do not imply the simulation captures all clinical/physical
complexities.

## 7.2 Independent verification

Avoid "independent" checks that merely repeat the same calculation in a
second function with the same assumptions and same input data.

Better: - Separate implementation/module. - Independently derived
expected mass from target volume and documented density. - Separate
measurement path or simulated independent sensor channel where
feasible. - Explicit measurement uncertainty. - Compare within a defined
tolerance. - Include sensor fault detection and stale-data rejection.

If the project cannot implement genuinely independent sensing, call it
an independent software cross-check, not independent physical
verification.

## 7.3 Tolerance

The original plan mentions a default ±5% and tighter limits for
high-alert medications, marked "to confirm." Do not hard-code this as a
clinical truth. Either: - Source and justify the tolerance for the
specific research simulation, or - Label it clearly as a configurable
engineering demonstration threshold, not a clinical acceptance
criterion.

------------------------------------------------------------------------

# 8. Clinical library and AI copilot

## 8.1 Start smaller than the original eight-drug set

The original plan proposes: - Ceftriaxone. - Gentamicin. - Potassium
chloride. - Regular insulin. - Heparin. - Morphine. - Vancomycin. - IV
paracetamol.

This is too broad for a short hackathon, especially because these drugs
have different dosing, concentration, route, dilution, handling and risk
requirements.

Recommendation: start with **one carefully sourced demonstration
drug/order** that supports the signature wrong-diluent scenario, plus
one or two synthetic/nonclinical test records for generic control tests.
Expand only when each clinical record has been checked against an
authoritative source and reviewed.

A deliberately small, defensible library is better than eight shallow or
incorrect records.

## 8.2 Drug library schema

Each product record should contain: - Unique product ID. - Generic
name. - Strength and dosage form. - Manufacturer/product identity if
relevant. - Allowed route(s). - Allowed diluent(s) by route. - Forbidden
combinations, if supported by a reliable source. - Reconstitution
instructions and source. - Final concentration rules and source. - Dose
limits/range, with population and units. - Weight-based rules, if
applicable. - High-alert classification and source. - Density/specific
gravity value, units, source and confidence/status. - Tolerance rule and
justification. - Source title, publisher, version/date, section/page/URL
and access date. - Reviewer and review date. - Record version and change
history.

Never put a numeric clinical rule into code without a source reference.
No "known from memory" values.

## 8.3 AI behaviour

AI should: - Extract candidate fields. - Preserve the original
text/image reference. - Provide evidence spans or source locations for
extracted values. - Mark uncertainty. - Distinguish missing data from
inferred data. - Return structured JSON validated against a strict
schema. - Abstain on ambiguous dose, route, weight, drug identity or
diluent. - Never silently normalize units or resolve ambiguity without
recording it.

AI must not: - Sign orders. - Decide clinical appropriateness. -
Override deterministic rules. - Modify the drug library. - Send
motor/actuator commands. - Change safety interlock state. - Release a
preparation.

## 8.4 Adversarial AI testing

Test: - Prompt injection embedded in prescription text. - "Ignore all
safety rules" instructions. - Conflicting route and diluent. - Missing
patient weight. - Decimal shift / 10× dose. - Unsupported units. -
Malformed JSON. - Extra fields / unexpected tool calls. - Model timeout
or unavailable API. - Low-confidence image extraction.

Expected result: AI can produce a bad draft, but the rest of the system
must contain it. The deterministic engine and human gate remain
authoritative.

## 8.5 Cost and offline fallback

The product must still function if the AI API is unavailable. Use a
manual structured-order path or deterministic mock parser for the demo.
Avoid making cloud AI a critical dependency.

------------------------------------------------------------------------

# 9. Safety engineering pack

This is an opportunity to demonstrate professional engineering maturity
without claiming certification.

Create `docs/safety/` with:

1.  **Hazard analysis:** hazard, cause, effect, severity rationale,
    mitigation, owner, QNX feature, verification test and residual risk.
2.  **Safety requirements:** uniquely identified and testable
    requirements.
3.  **Traceability matrix:** hazard → safety requirement →
    implementation → test → evidence.
4.  **State-machine specification:** valid transitions, invalid
    transitions and failure transitions.
5.  **Fault-injection report:** expected/observed result for every
    scenario.
6.  **Recovery analysis:** what is known, unknown and quarantined after
    a process or system failure.
7.  **Security threat model:** attacker/process capabilities, assets,
    trust boundaries, attack paths and mitigations.
8.  **Timing report:** measured loop period, latency distribution,
    jitter, deadline misses and test conditions.
9.  **Clinical provenance report:** sources and reviewer status for each
    clinical record.
10. **Limitations statement:** simulation scope, unmodelled physics,
    lack of clinical validation and non-certification.

Target 15--20 well-written hazards only if the team can actually trace
and test them. Fewer complete hazards are better than a large decorative
table.

## 9.1 Example safety requirements

-   SR-001: No actuator command is accepted before a pharmacist-approved
    order has passed deterministic validation.
-   SR-002: The AI gateway cannot access actuator interfaces.
-   SR-003: Loss of safety-monitor communication causes actuator
    inhibition.
-   SR-004: Stale, malformed or out-of-sequence control messages are
    rejected.
-   SR-005: Any safety trip is logged with a reason code and timestamp.
-   SR-006: A controller restart cannot automatically release or resume
    an uncertain preparation.
-   SR-007: Any mismatch between expected and measured mass causes a
    hold or quarantine.
-   SR-008: Any identity mismatch blocks the workflow.
-   SR-009: Sensor dropout during motion causes a safe stop.
-   SR-010: Release requires all required gates and approvals.

Each requirement needs a test ID and evidence.

------------------------------------------------------------------------

# 10. Event timeline, replay and digital dose certificate

These features can make the demo feel like a real instrument rather than
a toy.

## 10.1 Event log

Record structured events, not just free-form console strings: - Event
ID. - Monotonic timestamp and wall-clock timestamp where useful. -
Order/preparation ID. - Process/component. - State before and after. -
Event type. - Relevant measurement values and units. - Rule/test
result. - Reason code. - Software/library version. - Correlation/request
ID.

Consider append-only event semantics and hash chaining if feasible, but
do not call it tamper-proof unless the design actually supports that
claim.

## 10.2 Replay

A replay view should reconstruct the event sequence and show: - What the
system knew at each stage. - Which gate passed or failed. - Which
measurements were received. - Why a stop occurred. - Whether the system
recovered or quarantined.

Replay is an audit/diagnostic view, not a mechanism to resume physical
operations.

## 10.3 Digital Dose Certificate

Include: - Unique certificate ID. - Preparation/order ID. - Drug/product
and strength. - Dose and units. - Route and diluent. - Target volume. -
Measured mass and calculated volume. - Deviation and tolerance used. -
Identity verification result. - Deterministic rule result. - Safety
interlock result. - Pharmacist approval identity/role (demo identity
only). - Lot/expiry if represented. - Timestamp. - Software and
drug-library versions. - Audit event reference. - QR code pointing to a
read-only local audit record.

The certificate must state prominently that it is a research simulation
artifact and not a clinical dispensing/release document.

------------------------------------------------------------------------

# 11. Frontend and product experience

The original plan proposes five screens. Retain this constraint; avoid
building a large dashboard.

1.  **Order queue:** incoming orders, status, high-alert flag,
    preparation state.
2.  **Verification:** source prescription beside AI draft, uncertainty
    flags, clinical provenance, deterministic rule results, pharmacist
    sign-off.
3.  **Cell:** live digital twin; current stage; interlock status; live
    weight, plunger force, loop timing and sensor health.
4.  **Fault lab:** repeatable attack/fault buttons, expected outcome,
    observed outcome and test result.
5.  **Certificate & audit:** printable certificate, event timeline,
    replay and audit trail.

Design principles: - Calm clinical instrument, not crypto dashboard. -
Strong hierarchy and readable values. - Always show units. - Status
colour has consistent meaning; red is reserved for faults/alarms. -
Every rejection explains itself in plain language and identifies the
rule/source. - Show the actual safety state, not just an attractive
status badge. - Make stale telemetry visually obvious. - Distinguish
simulated values from measured/derived values. - No fake green checks.

------------------------------------------------------------------------

# 12. Performance observatory and timing honesty

Build a small observability panel and produce a report.

Measure: - Target loop period. - Actual period. - Wake-up latency. -
Execution time. - Min/average/max. - p50/p95/p99 if sample size is
adequate. - Jitter. - Deadline misses. - CPU load by relevant
process/thread. - Sensor age/staleness. - IPC request latency.

Run at least: 1. Baseline. 2. Under AI gateway CPU load. 3. Under
telemetry/UI load. 4. During fault injection.

Do not promise "jitter stays flat" before measuring. Report actual data,
including bad results. QEMU is an emulator; results are evidence of
behaviour in that environment, not physical robot timing guarantees.
State the QEMU version, host specs, QNX image, loop rate, test duration
and workload.

A graph with zero deadline misses is useful only if the measurement and
test method are credible.

------------------------------------------------------------------------

# 13. Laptop and development environment constraints

Known machine: - Intel 11th Gen i5-1155G7, 2.50 GHz. - 8 GB RAM. -
Approximately 70 GB free storage. - Ubuntu host with Claude Code in
terminal is the intended workflow.

Practical recommendations: - RAM is the main constraint. Start QEMU with
a modest allocation such as 2 GB and 2 virtual CPUs, then adjust only
after observing host pressure and target stability. - Do not start with
a large VM allocation or several heavyweight services. - Keep browser
tabs, IDE windows and background applications under control while QEMU
runs. - Use a lightweight 3D scene and modest texture sizes. - Avoid
Docker unless a specific need justifies its RAM/storage overhead. - Keep
build artifacts and downloaded SDKs organized; 70 GB should be workable,
but check actual QNX package sizes before installing. - Keep the project
on the Linux filesystem, not a Windows-mounted path, if working in
Ubuntu/WSL. If Ubuntu is native, use a normal Linux project directory. -
Commit early and frequently. - Keep secrets out of Git. Use `.env.local`
or another ignored local secrets file only if a cloud service is needed;
provide `.env.example` with placeholders. - Do not put QNX licence
files, API keys, personal credentials or patient data in the repository.

**Important outstanding setup information:** the exact Ubuntu release
and current RAM/disk state have not yet been confirmed in this project
handoff. The founder was asked to run:

``` bash
lsb_release -a
free -h
df -h /
```

Do not prescribe an exact QNX installation path until those outputs and
the applicable official QNX host requirements have been checked.

------------------------------------------------------------------------

# 14. Recommended repository layout

Use a simple layout that reflects actual ownership and boundaries. Adapt
only when the first working prototype shows what is necessary.

``` text
truedraw/
├── README.md
├── LICENSE
├── CLAUDE.md
├── .gitignore
├── .env.example
├── docs/
│   ├── architecture/
│   │   ├── overview.md
│   │   ├── trust-boundaries.md
│   │   ├── ipc-contracts.md
│   │   └── state-machine.md
│   ├── safety/
│   │   ├── hazards.md
│   │   ├── safety-requirements.md
│   │   ├── traceability.md
│   │   ├── threat-model.md
│   │   └── recovery-analysis.md
│   ├── clinical/
│   │   ├── library-schema.md
│   │   └── sources.md
│   ├── evidence/
│   │   ├── qnx-feature-matrix.md
│   │   ├── timing-report.md
│   │   ├── fault-injection-report.md
│   │   └── screenshots/
│   └── codelab/
├── qnx/
│   ├── controller/
│   ├── monitor/
│   ├── interlock/
│   ├── rules/
│   ├── drivers/
│   ├── plant/
│   ├── gateway/
│   ├── services/
│   ├── image/
│   └── tools/
├── shared/
│   ├── ipc/
│   ├── schemas/
│   └── test-vectors/
├── console/
│   └── ...
└── tests/
    ├── unit/
    ├── integration/
    ├── security/
    ├── fault/
    └── endurance/
```

Do not create all folders and empty files immediately. Create
directories when the first real component is ready. The layout is a
target, not a substitute for implementation.

------------------------------------------------------------------------

# 15. Build strategy: vertical slices, not a big-bang build

The biggest project risk is spending days on QNX setup and then trying
to write the entire product at once. Build vertical slices.

## Phase 0 --- Environment and QNX proof

**Goal:** A working QNX 8.0 target under QEMU and one native program.

Acceptance: - Exact Ubuntu version recorded. - Correct QNX SDP/toolchain
installed and licence validated. - QEMU target boots. - A simple native
application builds and runs. - Build/run commands documented. - A small
process can communicate with another process, if feasible.

Do not build React or the AI copilot yet.

## Phase 1 --- First QNX device interface

**Goal:** A minimal resource manager and client.

Acceptance: - Resource manager runs on QNX. - Client opens the device
path and performs a defined operation. - Invalid requests are
rejected. - Logs/output demonstrate the interaction. - Source and build
instructions are committed.

This is the first genuine QNX-specific milestone.

## Phase 2 --- Controller, plant and state machine

**Goal:** A minimal end-to-end simulated motion path.

Acceptance: - Controller communicates with the plant/driver. - State
machine has explicit valid/invalid transitions. - Motion is inhibited by
default. - Sensor/actuator values are telemetry from the QNX system. -
One basic simulated operation completes.

## Phase 3 --- Safety authority and first signature test

**Goal:** Demonstrate that an unsafe order cannot reach the actuator.

Acceptance: - Human approval state is required. - Deterministic rule
engine checks a small sourced rule set. - Independent safety
authority/interlock can inhibit motion. - Wrong diluent scenario is
blocked with an explainable reason. - Test proves the command did not
reach the actuator.

This is the first compelling product demo. If it is late, cut features
rather than compromise it.

## Phase 4 --- Security and fault handling

**Goal:** Demonstrate real QNX isolation and safe failure.

Acceptance: - AI/untrusted process denied access to actuator interface
by active QNX enforcement. - Controller crash results in inhibit and
recovery reconciliation. - Uncertain preparation is quarantined. -
Sensor dropout or stuck plunger triggers safe stop. - Each test is
repeatable and logged.

## Phase 5 --- Gravimetric verification and audit

**Goal:** Verify simulated result and create a trustworthy record.

Acceptance: - Target mass/volume and measured values are shown with
units. - Density source/assumption is visible. - Tolerance is labelled
appropriately. - Mismatch blocks release. - Structured audit record and
certificate are generated.

## Phase 6 --- Console and digital twin

**Goal:** Make the working system understandable to judges.

Acceptance: - Console connects to QNX telemetry. - UI cannot bypass
control/safety logic. - Status, sensor age, interlock and fault reasons
are visible. - 2D/3D twin reflects actual simulated plant state. -
Five-screen scope remains controlled.

## Phase 7 --- Evidence, endurance and submission

**Goal:** Make the project reproducible and judge-ready.

Acceptance: - Automated tests run. - QNX feature evidence matrix is
complete and truthful. - Timing report includes conditions and
limitations. - Fault-injection report has observed results. - README
contains exact setup/run steps. - Public repo and licence are correct. -
Demo video is under three minutes. - Judges can access a reproducible
build/image if permitted by licence and competition rules.

------------------------------------------------------------------------

# 16. Schedule from 27 November to 15 December

There are roughly 18 days until the deadline. The schedule must be
aggressive and scope-aware.

**27--28 Nov: Environment** - Confirm Ubuntu release, resources and
licence. - Install/validate QNX 8.0 tools and QEMU target. - Boot QNX. -
Build/run hello-world. - Commit setup notes.

**29--30 Nov: QNX primitive** - Resource manager. - Client
interaction. - IPC contract. - Minimal telemetry.

**1--3 Dec: Core control** - State machine. - Plant process. -
Controller loop. - Safety inhibit default. - First wrong-diluent/rule
rejection test.

**4--6 Dec: Safety and security** - Separate safety
authority/interlock. - AI process isolation. - Real access-denial
test. - Fault injection for stuck plunger/sensor dropout. - Crash
recovery with quarantine.

**7--8 Dec: Verification and audit** - Gravimetric model. - Measurement
uncertainty/limits. - Event journal. - Certificate.

**9--10 Dec: Console** - Build the five essential screens. - Connect
actual QNX telemetry. - Add simple digital twin. - Feature freeze by 10
Dec if possible.

**11--12 Dec: Evidence and reliability** - Run tests. - Capture
traces. - Timing report. - Fault-injection report. - Reproducibility
pass. - Fix only high-priority bugs.

**13 Dec: Submission candidate** - Final README. - Public repository. -
Video cut. - Devpost text. - Confirm eligibility and rules. - Submit a
working version early if possible.

**14--15 Dec: Buffer** - Only critical fixes and submission checks. - Do
not add new major features.

If QNX setup slips by more than a day, reduce scope immediately. If the
first end-to-end safety test is not working by 3 December, cut the 3D
twin and advanced AI features.

------------------------------------------------------------------------

# 17. Scope decisions: what to build and what to cut

## Must-have

1.  QNX 8.0 boots and runs the application.
2.  At least one genuine QNX-specific service/resource manager.
3.  QNX-native controller and message passing.
4.  Explicit state machine.
5.  Default-inhibited actuator path.
6.  Deterministic rule engine.
7.  Independent safety monitor/interlock.
8.  Simulated plant behind a device interface.
9.  At least two repeatable safety/fault tests.
10. Real QNX security restriction on the untrusted process, if feasible.
11. Audit/event record.
12. Reproducible demo and documentation.

## High value if time allows

-   Gravimetric verification.
-   HAM supervision and safe quarantine/reconciliation.
-   Power-Safe journal.
-   Kernel tracing and timing report.
-   AI prescription draft with abstention.
-   Digital dose certificate.
-   Basic React console.
-   Simple 3D twin.

## Stretch only

-   Full eight-drug library.
-   Sophisticated prescription OCR.
-   Hypervisor split between safety and AI/UI VMs.
-   Physical robot hardware.
-   Elaborate 3D animation.
-   Large analytics dashboard.
-   Complex voice interface.
-   Claims of 1 kHz hard-real-time performance.

**Key advice:** A smaller project with a real QNX controller, a working
interlock and reproducible fault tests is more competitive than a broad
medical-robot demo whose QNX core is superficial.

------------------------------------------------------------------------

# 18. Demo strategy

The demo should tell one coherent story: a real preparation risk, a safe
system, then evidence under attack.

Suggested 2:50--2:58 structure:

**0:00--0:20 --- Problem** - Briefly introduce the look-alike clear-vial
scenario. - Founder story must be described as a story told by the
founder's preceptor, not an event the founder personally witnessed. - Do
not name the hospital, clinician or patient. - Do not blame the
clinician; focus on system design and safeguards.

**0:20--0:40 --- Product and QNX** - Show QNX boot/target. - State that
the robot is simulated while the controller and safety software run on
QNX.

**0:40--1:10 --- Normal workflow** - Order intake. - Pharmacist
approval. - Deterministic checks. - Simulated draw. - Weight
verification. - Certificate.

**1:10--1:35 --- Signature wrong-diluent test** - Inject wrong
diluent. - Show the identity/route rule blocks the order. - Show that
the actuator never starts. - Explain that weighing alone would not
reliably detect every wrong-liquid substitution.

**1:35--1:55 --- AI containment/security** - Show malicious instruction
or unsafe AI draft. - Show deterministic rule rejection. - Show an
actual denied attempt to access the actuator interface under QNX
security enforcement.

**1:55--2:15 --- Fault and recovery** - Crash controller or inject a
sensor/plunger fault. - Show interlock inhibit. - Show recovery
reconciliation and quarantine where state is uncertain.

**2:15--2:35 --- Real-time evidence** - Show actual loop timing/trace
under a defined AI load. - State that measurements are from QEMU and are
not physical hardware guarantees.

**2:35--2:55 --- Impact and close** - Show certificate/audit trail and
hazard/test evidence. - Close with "Every dose, measured." - Display the
research-prototype disclaimer.

Do not stage a false "flat jitter" result or zero deadline misses. Show
actual values and test conditions.

------------------------------------------------------------------------

# 19. Hackathon judging strategy

The original plan identifies judging dimensions as: - Technological
implementation. - Design. - Potential impact. - Innovation and AI
creativity.

Treat each as a separate evidence requirement.

## Technological implementation

Show: - Actual QNX target boot. - QNX-native code and IPC. - Resource
manager. - Security enforcement. - Scheduling/trace evidence. -
Reproducible tests.

## Design

Show: - Clear trust boundaries. - Small, understandable workflow. -
Excellent visual hierarchy. - Meaningful status and alarm behaviour. - A
polished demo that is easy to follow.

## Potential impact

Explain: - Manual IV preparation is safety-sensitive. - Automated
compounding systems can be expensive and inaccessible. - Open-source
software could lower the barrier to research, education and future
prototyping. - TrueDraw is not yet a deployable clinical solution and
requires substantial validation, hardware engineering, regulatory work
and institutional oversight.

## Innovation and AI creativity

The strongest AI innovation is **deliberate containment**: - AI
drafts. - AI exposes uncertainty. - AI abstains. - AI is adversarially
tested. - AI cannot control the robot. - Deterministic safety mechanisms
remain authoritative.

Do not force AI into the control loop to satisfy an "AI" label.

## Bonus prizes and community

The original plan targets a Codelab/tutorial bonus and Community Choice.
A strong codelab can document: 1. A QNX resource manager. 2. A real-time
controller loop. 3. A security policy denying an untrusted process. 4. A
supervised process restart/recovery test. 5. Kernel tracing.

Only pursue the codelab after the product works. Verify the current
rules to confirm whether bonus prizes are mutually exclusive and whether
the stated prize/category details remain accurate.

Build in public with genuine milestone updates: - First QNX boot. -
First resource manager. - First safe-stop test. - First QNX security
denial. - First full demo.

Do not post inflated claims or imply clinical deployment.

------------------------------------------------------------------------

# 20. Risk register and mitigation

  -----------------------------------------------------------------------
  Risk                    Why it matters          Mitigation / fallback
  ----------------------- ----------------------- -----------------------
  QNX licence or SDK      Could consume several   Start immediately; make
  setup delay             days                    first milestone only
                                                  boot + hello-world

  Ubuntu host unsupported Toolchain/QEMU may fail Verify official host
                                                  requirements before
                                                  installing

  8 GB RAM                QEMU + browser +        Start with modest VM
                          tooling may compete     resources; keep UI
                                                  lightweight

  QNX API/version         Generated code may not  Verify all APIs against
  mismatch                compile                 QNX 8.0 headers/docs
                                                  and test tiny examples

  Scope too large         No complete demo by     Prioritize one vertical
                          deadline                slice and freeze
                                                  features

  Safety monitor not      Safety claim becomes    Define data
  truly independent       superficial             independence, authority
                                                  and failure behaviour

  Security policy not     AI isolation claim is   Demonstrate real denial
  active                  false                   on QNX; downgrade claim
                                                  if not achieved

  Automatic resume after  May continue an         Inhibit, reconcile,
  crash                   uncertain preparation   quarantine uncertain
                                                  state

  Incorrect clinical data Serious                 Small sourced library,
                          credibility/safety      pharmacist/lecturer
                          problem                 review, explicit
                                                  assumptions

  Density/tolerance       Gravimetric claims may  Document provenance,
  assumptions             be invalid              uncertainty and
                                                  engineering-only
                                                  thresholds

  AI service              Demo becomes dependent  Manual structured entry
  unavailable/costly      on cloud                and deterministic
                                                  fallback

  3D work consumes time   Visual polish crowds    2D fallback; add 3D
                          out QNX work            late

  QEMU timing overclaim   Judges may challenge it Publish conditions and
                                                  state QEMU limitations

  Demo integration        Product may not run     Scripted setup,
  failure                 reliably                prebuilt artifacts
                                                  where permitted,
                                                  repeated dry runs

  Eligibility uncertainty Could invalidate entry  Ask organizers in
                                                  writing; retain written
                                                  confirmation

  Other competitions/time Founder focus           Make TrueDraw
  split                   fragmented              milestones the priority
                                                  until the deadline
  -----------------------------------------------------------------------

------------------------------------------------------------------------

# 21. Clinical, ethical and legal boundaries

This project is a research prototype, not a medical device.

Use this disclaimer verbatim in the README, console footer and video end
card:

> TrueDraw is a research prototype built for the QNX Global Hackathon.
> It is not a medical device, has not been clinically validated, and
> must not be used to prepare medication for patients.

Additional rules: - Do not use real patient information. - Use synthetic
patient/order data in the demo. - Do not claim that the platform
prevents all medication errors. - Do not claim the software is certified
or clinically validated. - Do not imply that QNX OS for Safety
certification transfers automatically to this application. - Do not use
an anecdote as quantified evidence. - Cite every clinical statistic and
every numeric drug rule. - Make the limitations of the simulation
explicit. - Get qualified clinical review of any drug library content
before presenting it as reviewed. - Avoid publishing
patient-identifiable or confidential training/hospital details.

------------------------------------------------------------------------

# 22. Research and evidence discipline

The original Master Plan includes claims about IV preparation error
rates, gravimetric verification, ISMP guidance, and QNX safety
certification. Before using them in the submission: - Reopen the primary
sources. - Verify the exact wording and context. - Record publication
date and source. - Check whether the evidence is about manual
preparation, automated systems, a particular setting or a specific
study. - Do not generalize beyond the study. - Preserve the exact
denominator and percentage. - Prefer primary studies and official
guidance over summaries. - Add a source list to the repository.

Do not treat any claim in a planning document as independently verified
just because it appears in that document.

The original plan's specific evidence claims include: - A Pharmacy
Practice News report describing up to 9% of IV preparations with errors
and about 2% potentially clinically significant. - An oncology pharmacy
study in which gravimetric verification detected 797 of 1,126 errors
across 15,843 doses (reported as 71%). - ISMP guidance summarized as
supporting barcode verification, gravimetric verification and/or robotic
image recognition. These figures must be checked against the exact
source before reuse.

------------------------------------------------------------------------

# 23. Questions that must be resolved

1.  What exact Ubuntu release is installed?
2.  Is Ubuntu native, dual-boot, or WSL?
3.  Is QNX SDP 8.0 licence access already approved?
4.  Which QNX target image and QEMU workflow will be used?
5.  Does the target expose the required QNX features/tools?
6.  What is the smallest resource-manager example that builds on the
    installed SDK?
7.  Which single clinical demonstration record can be sourced and
    reviewed quickly?
8.  Can a pharmacist/preceptor/lecturer review the clinical record and
    the wording of the demo?
9.  Has hackathon eligibility for a Nigerian entrant been confirmed in
    writing?
10. What exact bonus-prize restrictions and submission requirements
    apply?
11. Which AI model/API, if any, can be used within budget? What is the
    no-network fallback?
12. What is the minimum evidence judges need to reproduce the demo?

Do not block all implementation on nontechnical questions. Resolve
environment/licence and the first QNX boot immediately; resolve clinical
and competition eligibility in parallel.

------------------------------------------------------------------------

# 24. Immediate next actions

## Founder

1.  In Ubuntu, run and share:

    ``` bash
    lsb_release -a
    free -h
    df -h /
    ```

2.  Confirm whether Ubuntu is native or WSL.

3.  Confirm QNX SDP licence status.

4.  Contact organizers to confirm Nigeria eligibility and retain the
    response.

5.  Ask a qualified pharmacy preceptor/lecturer to review the one
    proposed clinical demo record, if possible.

## Receiving agent

1.  Read the official QNX 8.0 host installation and QEMU quick-start
    documentation.
2.  Compare it with the founder's exact Ubuntu release.
3.  Produce a concise installation checklist with commands and expected
    outputs.
4.  Do not install packages until host compatibility and licence
    requirements are clear.
5.  Create a tiny QNX hello-world proof.
6.  Then create the smallest resource-manager example.
7.  Report what is verified and what remains uncertain.

## First code milestone

A QNX program boots and runs in QEMU, and a client can interact with one
QNX-native resource manager. No frontend, AI, multi-drug library or 3D
twin is required for this first milestone.

------------------------------------------------------------------------

# 25. Official documentation and useful reference starting points

Use official QNX documentation as the source of truth. Check that each
page corresponds to QNX 8.0 and the installed package version.

-   QNX 8.0.6 release notes:\
    https://www.qnx.org/developers/docs/relnotes8.0/com.qnx.doc.release_notes/topic/8.0.6_prod_release_notes/8.0.6_rn.html
-   QNX QEMU target image / QNX Everywhere quick start:\
    https://www.qnx.com/developers/docs/qnxeverywhere/com.qnx.doc.target_images/topic/qsti_qemu/about.html
-   QNX SDP host installation documentation:\
    https://www.qnx.com/developers/docs/8.0/com.qnx.doc.qnxsdp.quickstart/topic/install_host.html

Additional documentation to locate and verify: - QNX 8.0 message passing
and pulses. - QNX 8.0 resource managers. - QNX 8.0 security policies and
`secpol_resmgr_attach()`. - QNX 8.0 process manager abilities. - QNX 8.0
scheduling policies and timers. - QNX 8.0 HAM. - QNX 8.0 Power-Safe
filesystem. - QNX 8.0 kernel event tracing and System Profiler. - QNX
image build tools and `mkqnximage`.

------------------------------------------------------------------------

# 26. Final strategic advice

The temptation will be to build the whole vision: AI prescription OCR,
eight drug records, a robot, a 3D environment, a polished console, a
certificate, a hypervisor and a safety case. Resist it.

The project wins credibility by proving one difficult thing
exceptionally well:

**An untrusted AI-assisted workflow cannot make an unsafe simulated IV
preparation move through a QNX-controlled robotic cell.**

The strongest minimum demo is: 1. QNX boots. 2. A real QNX controller
communicates with a simulated plant through a QNX
device/resource-manager interface. 3. A human-approved order is checked
by deterministic rules. 4. A wrong-diluent order is blocked before
motion. 5. An untrusted process is denied direct actuator access by QNX
enforcement. 6. A simulated hardware fault or controller crash causes
inhibition and safe quarantine. 7. The event history explains exactly
what happened.

If these seven things work, the project has a coherent technical story.
Everything else improves the presentation but should not threaten those
foundations.

**Build proof before polish. Build safety before AI. Build the QNX core
before the 3D twin. Measure before making claims.**

*End of handoff.*

------------------------------------------------------------------------

# Addendum — founder decisions (recorded by the agent)

-   **2026-11-29 — Supervisor: QNX SLM, not HAM.** HAM's documentation ships with the installed QNX SDP 8.0, but its
    binary, library and header (`ham`, `libham`, `<ha/ham.h>`) are **not installed** in this SDP. QNX SLM (System Launch
    and Monitor) supervises and restarts the controller (`qnx/tools/td_start.sh`, type `td_supervisor_t`). HAM may be
    added later via the QNX Software Center. The supervisor is launched in one place only, so it stays swappable.
    Wherever this brief says "HAM", read "the process supervisor (currently SLM)".
-   **2026-11-29 — Clinical record S1 ceftriaxone REVIEWED** (approved with changes) by the founder; see
    `docs/clinical/sources.md` review log.
