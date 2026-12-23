find_program(BRAZIER_OPENSSL_EXECUTABLE NAMES openssl)
if(NOT BRAZIER_OPENSSL_EXECUTABLE)
	message(FATAL_ERROR "OpenSSL executable is required to prepare TLS test certificates")
endif()

function(run_test_openssl)
	execute_process(
		COMMAND "${BRAZIER_OPENSSL_EXECUTABLE}" ${ARGN}
		RESULT_VARIABLE result
		ERROR_VARIABLE error_output
	)

	if(NOT result EQUAL 0)
		message(FATAL_ERROR "OpenSSL test-certificate command failed: ${error_output}")
	endif()
endfunction()

set(TEST_CERT_DIR "${CMAKE_BINARY_DIR}/certs")
set(APP_CERT_DIR "${CMAKE_BINARY_DIR}/app/certs")
set(TEST_CA_CERT "${TEST_CERT_DIR}/ca.crt")
set(APP_SERVER_CERT "${APP_CERT_DIR}/server.crt")

file(MAKE_DIRECTORY "${TEST_CERT_DIR}" "${APP_CERT_DIR}")

if(NOT EXISTS "${APP_SERVER_CERT}" OR NOT EXISTS "${APP_CERT_DIR}/server.key")
	run_test_openssl(
		req -x509 -newkey rsa:2048 -sha256 -days 365 -nodes
		-keyout "${APP_CERT_DIR}/server.key"
		-out "${APP_SERVER_CERT}"
		-subj /CN=localhost
		-addext subjectAltName=DNS:localhost,IP:127.0.0.1
	)
endif()

if(NOT EXISTS "${TEST_CA_CERT}" OR NOT EXISTS "${TEST_CERT_DIR}/ca.key"
		OR NOT EXISTS "${TEST_CERT_DIR}/server.crt" OR NOT EXISTS "${TEST_CERT_DIR}/server.key"
		OR NOT EXISTS "${TEST_CERT_DIR}/client.crt" OR NOT EXISTS "${TEST_CERT_DIR}/client.key")
	run_test_openssl(genrsa -out "${TEST_CERT_DIR}/ca.key" 2048)
	run_test_openssl(
		req -x509 -new -nodes -key "${TEST_CERT_DIR}/ca.key" -sha256 -days 1825
		-out "${TEST_CA_CERT}" -subj /CN=Test-CA
		-addext basicConstraints=critical,CA:TRUE,pathlen:0
		-addext keyUsage=critical,keyCertSign,cRLSign
	)

	run_test_openssl(genrsa -out "${TEST_CERT_DIR}/server.key" 2048)
	run_test_openssl(
		req -new -key "${TEST_CERT_DIR}/server.key"
		-out "${TEST_CERT_DIR}/server.csr" -subj /CN=localhost
	)
	file(WRITE "${TEST_CERT_DIR}/server_ext.cnf"
		"basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature,keyEncipherment\nextendedKeyUsage=serverAuth\nsubjectAltName=DNS:localhost,IP:127.0.0.1\n"
	)
	run_test_openssl(
		x509 -req -in "${TEST_CERT_DIR}/server.csr"
		-CA "${TEST_CA_CERT}" -CAkey "${TEST_CERT_DIR}/ca.key"
		-CAcreateserial -out "${TEST_CERT_DIR}/server.crt" -days 365 -sha256
		-extfile "${TEST_CERT_DIR}/server_ext.cnf"
	)

	run_test_openssl(genrsa -out "${TEST_CERT_DIR}/client.key" 2048)
	run_test_openssl(
		req -new -key "${TEST_CERT_DIR}/client.key"
		-out "${TEST_CERT_DIR}/client.csr" -subj /CN=brazier-client
	)
	file(WRITE "${TEST_CERT_DIR}/client_ext.cnf"
		"basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\nextendedKeyUsage=clientAuth\n"
	)
	run_test_openssl(
		x509 -req -in "${TEST_CERT_DIR}/client.csr"
		-CA "${TEST_CA_CERT}" -CAkey "${TEST_CERT_DIR}/ca.key"
		-CAcreateserial -out "${TEST_CERT_DIR}/client.crt" -days 365 -sha256
		-extfile "${TEST_CERT_DIR}/client_ext.cnf"
	)

	file(REMOVE
		"${TEST_CERT_DIR}/server.csr"
		"${TEST_CERT_DIR}/server_ext.cnf"
		"${TEST_CERT_DIR}/client.csr"
		"${TEST_CERT_DIR}/client_ext.cnf"
		"${TEST_CERT_DIR}/ca.srl"
	)
endif()

if(NOT EXISTS "${APP_CERT_DIR}/invalid_ca.crt")
	run_test_openssl(genrsa -out "${APP_CERT_DIR}/invalid_ca.key" 2048)
	run_test_openssl(
		req -x509 -new -nodes -key "${APP_CERT_DIR}/invalid_ca.key" -sha256 -days 365
		-out "${APP_CERT_DIR}/invalid_ca.crt" -subj /CN=Invalid-Test-CA
		-addext basicConstraints=critical,CA:TRUE,pathlen:0
		-addext keyUsage=critical,keyCertSign,cRLSign
	)
	file(REMOVE "${APP_CERT_DIR}/invalid_ca.key")
endif()
