import type { CarState, DriverInput } from '../core/types';

/** Actuator overrides computed by the (external) ECUs and applied on top of driver input. */
export interface EcuActuators {
  throttleScale: number; // 0..1 multiplier on driver throttle (engine/TC cut)
  brakeScale: number; // 0..1 multiplier on driver brake (ABS pulsing)
  absActive: boolean;
  tcActive: boolean;
}

const NEUTRAL: EcuActuators = { throttleScale: 1, brakeScale: 1, absActive: false, tcActive: false };

/**
 * WebSocket link to the ECU bridge. Streams the player's live car state out and receives
 * actuator commands back. If the bridge is absent the game plays normally (drivers' input untouched).
 */
export class EcuLink {
  private ws: WebSocket | null = null;
  private act: EcuActuators = NEUTRAL;
  private lastRx = 0;
  private retry = 0;
  private seq = 0;

  constructor(private readonly url = `ws://${location.hostname || 'localhost'}:8765`) {
    this.connect();
  }

  get connected(): boolean {
    return this.ws?.readyState === WebSocket.OPEN;
  }

  private connect(): void {
    try {
      const ws = new WebSocket(this.url);
      ws.onopen = () => (this.retry = 0);
      ws.onmessage = (ev) => {
        try {
          this.act = JSON.parse(ev.data as string) as EcuActuators;
          this.lastRx = performance.now();
        } catch {
          /* ignore malformed packet */
        }
      };
      ws.onclose = () => {
        this.ws = null;
        setTimeout(() => this.connect(), Math.min(3000, 250 * ++this.retry));
      };
      ws.onerror = () => ws.close();
      this.ws = ws;
    } catch {
      setTimeout(() => this.connect(), 1000);
    }
  }

  /** Send one state sample (call once per physics step). */
  publish(car: CarState): void {
    if (!this.connected) return;
    const w = car.wheels;
    const steer = (w[0].steerAngle + w[1].steerAngle) * 0.5;
    this.ws!.send(
      JSON.stringify({
        n: this.seq++,
        speed: car.speed,
        throttle: car.engine.throttle,
        brake: car.engine.brake,
        steer,
        gear: car.engine.gear,
        rpm: car.engine.rpm,
        wheel: [w[0].spinRate, w[1].spinRate, w[2].spinRate, w[3].spinRate],
        slip: [w[0].slipRatio, w[1].slipRatio, w[2].slipRatio, w[3].slipRatio],
      }),
    );
  }

  /** Apply ECU actuator commands to the driver input. A stale link (>250 ms) means no override. */
  apply(input: DriverInput): EcuActuators {
    const fresh = performance.now() - this.lastRx < 250;
    const a = fresh ? this.act : NEUTRAL;
    input.throttle *= a.throttleScale;
    input.brake *= a.brakeScale;
    return a;
  }
}
