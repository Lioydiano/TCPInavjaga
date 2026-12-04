# Tests

We have integration tests under [`integration/`](integration/) and unit tests under [`unit/`](unit/).

## Adding a test

### Integration tests

> [!NOTE]
> TODO

### Unit test

> [!NOTE]
> A unit test often requires reducing entanglement of the desired unit from the rest of the headers, thus implying considerable refactoring effort.

After you have created your `.cpp` test file under [`unit/`](unit/), you have to create a target for it.

> [!NOTE]
> Currently we have a limitation of being unable to automatically determine which tests require which prerequisites, otherwise such a construct would provide a target for all unit tests.
> ```makefile
> $(BUILD_DIR)/tests/unit/%s.out: tests/unit/%s.cpp src/%s.cpp $(MAGIC)
> 	@mkdir -p $(dir $@)
> 	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS)
> ```

```makefile
$(BUILD_DIR)/tests/unit/wall_breach.out: tests/unit/wall_breach.cpp src/wall_breach.cpp | prepare-local-sista
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS)
```
*Sample unit test, taken from the case of [`wall_breach.cpp`](unit/wall_breach.cpp)*

Once the target is created, this wildcard will automatically include it in the `test-unit` target.

```makefile
UNIT_TEST_SRC = $(wildcard tests/unit/*.cpp)
```

## Running tests

GNU Make targets are provided for both integration and unit tests.

```makefile
test-integration: $(INTEGRATION_TEST_BIN)
	@set -e; for test in $(INTEGRATION_TEST_BIN); do $$test; done

test-unit: $(UNIT_TEST_BIN)
	@set -e; for test in $(UNIT_TEST_BIN); do $$test; done
```

```bash
make test # This runs both test-unit and test-integration
```
