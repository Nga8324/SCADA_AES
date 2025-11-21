PROGRAM PLC
  VAR
    START AT %QX0.0 : BOOL;
    PUMP1 AT %QX0.1 : BOOL;
    PUMP2 AT %QX0.2 : BOOL;
    VALVE1 AT %QX0.3 : BOOL;
    VALVE2 AT %QX0.4 : BOOL;
    TURBINE AT %QX0.6 : BOOL;
    GENERATOR AT %QX0.7 : BOOL;
    CONDENSOR AT %QX1.0 : BOOL;
    SYSTEM_ON AT %QX1.1 : BOOL;
    OVERLOAD AT %QX1.2 : BOOL;
    Current AT %MW0 : INT;
  END_VAR
  VAR
    pump1_counter : INT := 0;
    pump2_counter : INT := 0;
    valve1_counter : INT := 0;
    valve2_counter : INT := 0;
    condenser_counter : INT := 0;
    curUp_counter : INT := 0;
    curDown_counter : INT := 0;
  END_VAR

  IF Current > 300 THEN
      OVERLOAD := TRUE;
  ELSIF Current < 250 THEN
      OVERLOAD := FALSE;
  END_IF;

  IF START AND NOT OVERLOAD THEN

      SYSTEM_ON := TRUE;

      (* ---------- PUMP1 sau 2s (4 chu kỳ) ---------- *)
      IF NOT PUMP1 THEN
          pump1_counter := pump1_counter + 1;
          IF pump1_counter >= 4 THEN
              PUMP1 := TRUE;
          END_IF;
      END_IF;

      (* ---------- PUMP2 sau 3s từ khi PUMP1 ---------- *)
      IF PUMP1 AND NOT PUMP2 THEN
          pump2_counter := pump2_counter + 1;
          IF pump2_counter >= 6 THEN
              PUMP2 := TRUE;
          END_IF;
      END_IF;

      (* ---------- VALVE1 sau 2s từ khi PUMP2 ---------- *)
      IF PUMP2 AND NOT VALVE1 THEN
          valve1_counter := valve1_counter + 1;
          IF valve1_counter >= 4 THEN
              VALVE1 := TRUE;
          END_IF;
      END_IF;

      (* ---------- VALVE2 sau 4s từ khi VALVE1 ---------- *)
      IF VALVE1 AND NOT VALVE2 THEN
          valve2_counter := valve2_counter + 1;
          IF valve2_counter >= 8 THEN
              VALVE2 := TRUE;
          END_IF;
      END_IF;

      (* ---------- TURBINE & GENERATOR (Chạy theo Valve 2) ---------- *)
      TURBINE := VALVE2;
      GENERATOR := TURBINE;

      (* ---------- CONDENSOR sau 2s từ khi GENERATOR ---------- *)
      IF GENERATOR AND NOT CONDENSOR THEN
          condenser_counter := condenser_counter + 1;
          IF condenser_counter >= 4 THEN
              CONDENSOR := TRUE;
          END_IF;
      END_IF;

      (* --- ĐÃ BỎ VALVE 3 --- *)


      (* ================== TĂNG DÒNG ĐIỆN 10A / 1s ================== *)
      IF TURBINE THEN
          curUp_counter := curUp_counter + 1;   (* mỗi chu kỳ 500ms *)

          IF curUp_counter >= 2 THEN            (* 1s *)
              curUp_counter := 0;

              IF Current < 320 THEN
                  Current := Current + 10;
                  IF Current > 320 THEN
                      Current := 320;
                  END_IF;
              END_IF;
          END_IF;

      ELSE
          curUp_counter := 0;      (* reset để tránh dồn *)
      END_IF;


  (* ======================= STOP / OVERLOAD ======================== *)
  ELSIF OVERLOAD OR NOT START THEN

      SYSTEM_ON := FALSE;

      (* Reset trạng thái thiết bị *)
      PUMP1 := FALSE;
      PUMP2 := FALSE;
      VALVE1 := FALSE;
      VALVE2 := FALSE;
      (* VALVE3 đã bỏ *)
      TURBINE := FALSE;
      GENERATOR := FALSE;
      CONDENSOR := FALSE;

      (* Reset toàn bộ counters *)
      pump1_counter := 0;
      pump2_counter := 0;
      valve1_counter := 0;
      valve2_counter := 0;
      condenser_counter := 0;
      (* valve3_counter đã bỏ *)

      (* ========== GIẢM DÒNG 10A mỗi 1s khi hệ tắt ========== *)
      curDown_counter := curDown_counter + 1;

      IF curDown_counter >= 2 THEN        (* 1s *)
          curDown_counter := 0;

          IF Current > 0 THEN
              Current := Current - 10;
              IF Current < 0 THEN
                  Current := 0;
              END_IF;
          END_IF;
      END_IF;

      (* reset tăng dòng *)
      curUp_counter := 0;

  END_IF;
END_PROGRAM


CONFIGURATION Config0

  RESOURCE Res0 ON PLC
    TASK task0(INTERVAL := T#500ms,PRIORITY := 0);
    PROGRAM instance0 WITH task0 : PLC;
  END_RESOURCE
END_CONFIGURATION
